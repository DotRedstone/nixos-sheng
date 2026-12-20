# ---
# Module: Headless Generation Menu
# Description: Mobile NixOS stage-1 headless boot menu implementation
# Scope: Patch
# ---

module ShengHeadlessGenerationMenu
  extend self

  VOLUME_UP = [:KEY_VOLUMEUP, :KEY_UP]
  VOLUME_DOWN = [:KEY_VOLUMEDOWN, :KEY_DOWN]
  CONFIRM = [:KEY_POWER, :KEY_ENTER, :KEY_KPENTER]
  REQUEST_PATH = "/mnt/var/lib/sheng-boot-menu/requested"
  PENDING_SELECTION_PATH = "/mnt/var/lib/sheng-boot-menu/pending-generation"
  MENU_CONSOLE_PATH = "/dev/tty2"
  FALLBACK_CONSOLE_PATH = "/dev/tty3"
  FB_PATH = "/dev/fb0"
  FB_SYSFS = "/sys/class/graphics/fb0"
  OUTER_MARGIN = 64
  PANEL_MIN_Y = 24
  PANEL_MIN_WIDTH = 720
  PANEL_MAX_WIDTH = 1280
  PANEL_PADDING = 56
  FONT_SCALE = 4
  TITLE_FONT_SCALE = 6
  SUBTITLE_FONT_SCALE = 3
  HEADER_HEIGHT = 184
  ROW_HEIGHT = 128
  ROW_GAP = 16
  FOOTER_HEIGHT = 212
  SCROLLBAR_WIDTH = 8
  SCROLLBAR_GAP = 28
  FRAMEBUFFER_PAINTER = "sheng-fb-painter"
  FRAMEBUFFER_COMMAND_PATH = "/run/sheng-generation-menu.fbops"
  FRAMEBUFFER_COMMAND_MAGIC = "SFB1"
  MAX_FRAMEBUFFER_RECTANGLES = 10_000
  MAX_LINE_SAMPLES = 48
  BG = [0, 0, 0]
  PANEL_BG = BG
  PANEL_BORDER_COLOR = [82, 119, 195]
  ROW_BG = [17, 19, 23]
  CONTROL_BG = [25, 29, 36]
  SELECT_BG = [20, 35, 54]
  ACCENT = [126, 186, 228]
  TITLE_FG = [238, 238, 238]
  SELECT_FG = TITLE_FG
  SELECT_MUTED_FG = [156, 181, 205]
  NORMAL_FG = [210, 215, 222]
  MUTED_FG = [140, 148, 160]
  BOOT_FG = ACCENT
  EV_KEY = 1
  KEY_VOLUMEUP = 115
  KEY_VOLUMEDOWN = 114
  KEY_POWER = 116
  KEY_UP = 103
  KEY_DOWN = 108
  KEY_ENTER = 28
  KEY_KPENTER = 96
  INPUT_EVENT_SIZE = 24
  INPUT_SCAN_INTERVAL = 0.25
  NAVIGATION_REPEAT_DELAY = 0.4
  NAVIGATION_REPEAT_INTERVAL = 0.1
  INPUT_ACTION_CODES = {
    up: [KEY_VOLUMEUP, KEY_UP],
    down: [KEY_VOLUMEDOWN, KEY_DOWN],
    confirm: [KEY_POWER, KEY_ENTER, KEY_KPENTER]
  }


  def config()
    Configuration["sheng_generation_menu"] || {}
  end

  def enabled?()
    config()["enable"] == true
  end

  def timeout()
    [(config()["timeout"] || 3).to_i, 1].max
  end

  def monotonic_time()
    Process.clock_gettime(Process::CLOCK_MONOTONIC)
  rescue NameError, NoMethodError
    Time.now.to_f
  end

  def countdown_remaining(deadline)
    remaining = deadline - monotonic_time()
    return 0 if remaining <= 0

    whole_seconds = remaining.to_i
    whole_seconds + (remaining > whole_seconds ? 1 : 0)
  end

  def navigation_repeat_due?(pressed_at, last_repeat, now)
    now - pressed_at >= NAVIGATION_REPEAT_DELAY &&
      now - last_repeat >= NAVIGATION_REPEAT_INTERVAL
  end

  def requested?()
    File.exist?(REQUEST_PATH)
  end

  def consume_request()
    File.delete(REQUEST_PATH) if requested?()
  end

  def pending_selection_path()
    PENDING_SELECTION_PATH
  end

  def persist_pending_selection(generation)
    path = pending_selection_path()
    directory = File.dirname(path)
    temporary = "#{path}.tmp"
    FileUtils.mkdir_p(directory)
    File.open(temporary, "w", 0600) do |file|
      file.write("#{generation.path}\n")
      file.flush
    end
    File.rename(temporary, path)
  ensure
    File.delete(temporary) if temporary && File.exist?(temporary)
  end

  def consume_pending_selection(switch_root)
    path = pending_selection_path()
    return nil unless File.exist?(path)

    requested_path = File.read(path, 4096).strip
    File.delete(path)
    return nil if requested_path.empty?

    generation = Tasks::SwitchRoot::NixOSGeneration.generations().find do |candidate|
      candidate.path == requested_path
    end

    if generation.nil? && requested_path == switch_root.default_selection_path()
      candidate = Tasks::SwitchRoot::NixOSGeneration.new(requested_path)
      generation = candidate if candidate.exist?()
    end

    if generation
      $logger.info("Booting the pending sheng generation '#{requested_path}'.")
    else
      $logger.warn("Ignoring stale sheng generation selection '#{requested_path}'.")
    end
    generation
  rescue => error
    begin
      File.delete(path) if path && File.exist?(path)
    rescue
    end
    $logger.warn("Ignoring invalid pending sheng generation selection: #{error}")
    nil
  end

  def efi_boot?()
    File.directory?("/sys/firmware/efi")
  end

  def efi_generation()
    argument = System.cmdline().find { |item| item.start_with?("mobile-nixos.generation=") }
    return nil unless argument

    requested_path = argument.split("=", 2).last
    generation = Tasks::SwitchRoot::NixOSGeneration.generations().find do |candidate|
      candidate.path == requested_path && candidate.exist?()
    end
    if generation
      $logger.info("Booting EFI-selected sheng generation '#{requested_path}'.")
    else
      $logger.warn("Ignoring stale EFI generation selection '#{requested_path}'.")
    end
    generation
  end

  def reboot_with_pending_selection(generation)
    persist_pending_selection(generation)
    # This forced reboot bypasses stage-2's reboot.target marker service.
    marker = ShengEarlyChargeGuard.normal_reboot_marker_path()
    FileUtils.mkdir_p(File.dirname(marker))
    File.write("#{marker}.tmp", "normal-reboot\n")
    File.rename("#{marker}.tmp", marker)
    System.run("sync")
    $logger.info(
      "Saved sheng generation '#{generation.path}'; rebooting so stage-2 starts within the Qualcomm SSC registration window."
    )
    System.exec("reboot", "-f")
  ensure
    raise "Failed to reboot after saving sheng generation '#{generation.path}'"
  end

  def wait_for_release(keys)
    20.times do
      poll_input_action(0.01)
      break unless input_held?(keys)
    end
  end

  def input_devices()
    @input_devices ||= {}
  end

  def input_held()
    @input_held ||= {}
  end

  def input_open_flags()
    @input_open_flags ||= begin
      flags = File::RDONLY
      @input_nonblocking = File.const_defined?(:NONBLOCK)
      flags |= File::NONBLOCK if @input_nonblocking
      flags
    end
  end

  def key_codes(keys)
    keys.map do |key|
      case key
      when :KEY_VOLUMEUP
        KEY_VOLUMEUP
      when :KEY_VOLUMEDOWN
        KEY_VOLUMEDOWN
      when :KEY_POWER
        KEY_POWER
      when :KEY_UP
        KEY_UP
      when :KEY_DOWN
        KEY_DOWN
      when :KEY_ENTER
        KEY_ENTER
      when :KEY_KPENTER
        KEY_KPENTER
      else
        nil
      end
    end.compact
  end

  def remove_input_device(path)
    dev = input_devices.delete(path)
    input_held.delete(path)
    dev.close if dev && !dev.closed?
  rescue
  end

  def refresh_input_devices(force: false)
    now = Time.now.to_f
    if !force && @last_input_scan && now - @last_input_scan < INPUT_SCAN_INTERVAL
      return
    end

    @last_input_scan = now

    input_devices.keys.each do |path|
      remove_input_device(path) unless File.exist?(path)
    end

    Dir.glob("/dev/input/event*").sort.each do |path|
      next if input_devices.key?(path)

      begin
        input_devices[path] = File.open(path, input_open_flags())
        input_held[path] = {}
      rescue Errno::ENOENT, Errno::ENODEV, IOError, SystemCallError => error
        $logger.warn("Ignoring unavailable sheng generation menu input device #{path}: #{error}")
      end
    end
  end

  def input_action_for_code(code)
    return :up if INPUT_ACTION_CODES[:up].include?(code)
    return :down if INPUT_ACTION_CODES[:down].include?(code)
    return :confirm if INPUT_ACTION_CODES[:confirm].include?(code)

    nil
  end

  def unpack_input_event(data)
    return nil unless data && data.bytesize == INPUT_EVENT_SIZE

    bytes = data.bytes
    type = bytes[16] | (bytes[17] << 8)
    code = bytes[18] | (bytes[19] << 8)
    value = bytes[20] | (bytes[21] << 8) | (bytes[22] << 16) | (bytes[23] << 24)
    value -= 0x100000000 if value >= 0x80000000
    [type, code, value]
  rescue => error
    $logger.warn("Ignoring malformed sheng generation menu input event: #{error}")
    nil
  end

  def input_would_block?(error)
    error.respond_to?(:errno) && error.errno == 11
  end

  def read_input_events(path, dev)
    action = nil
    data = dev.sysread(INPUT_EVENT_SIZE * 32)
    offset = 0

    while data && offset + INPUT_EVENT_SIZE <= data.bytesize
      event = unpack_input_event(data[offset, INPUT_EVENT_SIZE])
      offset += INPUT_EVENT_SIZE
      next unless event

      type, code, value = event
      if type == EV_KEY
        input_held[path] ||= {}
        if value == 0
          input_held[path].delete(code)
        elsif value == 1 || value == 2
          input_held[path][code] = true
          # Kernel key-repeat rates differ between the tablet buttons and USB
          # keyboards. Emit only the press edge here; choose() provides one
          # predictable repeat clock for every navigation device.
          action ||= input_action_for_code(code) if value == 1
        end
      end

    end

    action
  rescue SystemCallError => error
    return action if input_would_block?(error)

    $logger.warn("Removing stale sheng generation menu input device #{path}: #{error}")
    remove_input_device(path)
    action
  rescue EOFError, IOError => error
    $logger.warn("Removing stale sheng generation menu input device #{path}: #{error}")
    remove_input_device(path)
    action
  end

  def poll_input_action(timeout)
    refresh_input_devices()

    readers = input_devices.values
    if readers.empty?
      sleep(timeout)
      return nil
    end

    ready = IO.select(readers, nil, nil, timeout)
    return nil unless ready

    ready[0].each do |dev|
      path = input_devices.key(dev)
      next unless path

      action = read_input_events(path, dev)
      return action if action
    end

    nil
  rescue => error
    $logger.warn("Ignoring sheng generation menu input polling failure: #{error}")
    sleep(timeout)
    nil
  end

  def input_held?(keys)
    codes = key_codes(keys)
    input_held.values.any? do |states|
      codes.any? { |code| states[code] }
    end
  end

  def console_path()
    @console_path || FALLBACK_CONSOLE_PATH
  end

  def console()
    @console ||= begin
      File.open(console_path(), "w")
    rescue
      $stderr
    end
  end

  def activate_console()
    if File.exist?("/run/sheng-boot-ui.disabled") || System.cmdline().include?("sheng.boot-ui=0")
      @framebuffer_failed = true
      System.run("chvt", "3")
      @console_path = FALLBACK_CONSOLE_PATH
      return
    end
    System.run("chvt", "2")
    @console_path = MENU_CONSOLE_PATH
  rescue System::CommandError => error
    @console_path = FALLBACK_CONSOLE_PATH
    $logger.warn("Could not switch to sheng generation menu console: #{error}")
  end

  def set_console_echo(enabled)
    if enabled
      System.run("stty", "-F", console_path(), "sane")
    else
      System.run(
        "stty",
        "-F",
        console_path(),
        "raw",
        "-echo",
        "-echoe",
        "-echok",
        "-echoctl",
        "-echoke",
        "min",
        "0",
        "time",
        "0"
      )
    end
  rescue System::CommandError => error
    $logger.warn("Could not update sheng generation menu console echo: #{error}")
  end

  def set_console_keyboard(enabled)
    mode = enabled ? "-u" : "-s"
    System.run("kbd_mode", mode, "-C", console_path())
  rescue System::CommandError => error
    $logger.warn("Could not update sheng generation menu keyboard mode: #{error}")
  end

  def suppress_console_logs()
    @previous_printk = File.read("/proc/sys/kernel/printk")
    File.write("/proc/sys/kernel/printk", "1\n")
  rescue => error
    $logger.warn("Could not suppress kernel logs during sheng generation menu: #{error}")
  end

  def restore_console_logs()
    File.write("/proc/sys/kernel/printk", @previous_printk) if @previous_printk
  rescue => error
    $logger.warn("Could not restore kernel console log level: #{error}")
  end

  def read_fb_integer(name, fallback)
    path = "#{FB_SYSFS}/#{name}"
    return fallback unless File.exist?(path)

    File.read(path).strip.to_i
  rescue
    fallback
  end

  def framebuffer_info()
    return if @fb_ready

    size = File.read("#{FB_SYSFS}/virtual_size").strip.split(",").map { |part| part.to_i }
    @fb_width = size[0]
    @fb_height = size[1]
    @fb_bpp = read_fb_integer("bits_per_pixel", 32)
    @fb_bytes = [@fb_bpp / 8, 2].max
    @fb_stride = read_fb_integer("stride", @fb_width * @fb_bytes)
    @fb_stride = @fb_width * @fb_bytes if @fb_stride <= 0
    @fb_ready = true
  end

  def draw_operations()
    @draw_operations ||= []
  end

  def mark_framebuffer_dirty(y, height)
    top = clamp(y, 0, @fb_height)
    bottom = clamp(y + height, 0, @fb_height)
    return if bottom <= top

    @dirty_top = top if !@dirty_top || top < @dirty_top
    @dirty_bottom = bottom if !@dirty_bottom || bottom > @dirty_bottom
  end

  def unblank_framebuffer()
    blank_path = "#{FB_SYSFS}/blank"
    return true unless File.exist?(blank_path)

    File.write(blank_path, "0\n")
    state = File.read(blank_path).strip
    raise IOError, "framebuffer remained blank (state #{state})" unless state == "0"

    true
  rescue => error
    $logger.warn("Could not unblank sheng generation menu framebuffer: #{error}")
    false
  end

  def framebuffer_rectangles()
    rectangles = []
    draw_operations().each do |operation|
      if operation[0] == :rect
        rectangles << operation
        next
      end

      x = operation[1]
      y = operation[2]
      width = operation[3]
      height = operation[4]
      text, fg, bg, scale, align = operation[5]
      rectangles << [:rect, x, y, width, height, bg]
      chars = []
      rendered_width = 0
      text.each_byte do |byte|
        code = byte >= 32 && byte <= 126 ? byte : 63
        advance = FONT_WIDTHS[scale][code - 32]
        break if rendered_width + advance > width

        chars << [code, advance]
        rendered_width += advance
      end
      start_x =
        case align
        when :right
          [width - rendered_width, 0].max
        when :center
          [(width - rendered_width) / 2, 0].max
        else
          0
        end

      chars.each do |code, advance|
        rectangles << [:glyph, x + start_x, y, advance, scale * 9, fg, code] if code != 32
        start_x += advance
      end
    end
    rectangles
  end

  def framebuffer_command_data(rectangles)
    raise IOError, "no framebuffer rectangles were generated" if rectangles.empty?()
    if rectangles.length > MAX_FRAMEBUFFER_RECTANGLES
      raise IOError, "framebuffer rectangle limit exceeded (#{rectangles.length})"
    end

    data = FRAMEBUFFER_COMMAND_MAGIC.dup
    rectangles.each do |operation|
      x, y, width, height, color = operation[1], operation[2], operation[3], operation[4], operation[5]
      data << [x, y, width, height].pack("v4")
      data << [color[0], color[1], color[2], operation[0] == :glyph ? operation[6] : 0].pack("C4")
    end
    data
  end

  def write_framebuffer_commands(path, rectangles)
    data = framebuffer_command_data(rectangles)
    file = File.open(path, "wb")
    written = 0
    while written < data.bytesize
      count = file.syswrite(data[written, data.bytesize - written])
      raise IOError, "short framebuffer command write" unless count && count > 0

      written += count
    end
    file.close
  rescue
    file.close if file && !file.closed?
    raise
  end

  def present_framebuffer()
    return unless @dirty_top && @dirty_bottom

    started_at = Time.now.to_f
    operation_count = draw_operations().length
    rectangles = framebuffer_rectangles()
    raise IOError, "sheng generation menu framebuffer is blank" unless unblank_framebuffer()
    begin
      write_framebuffer_commands(FRAMEBUFFER_COMMAND_PATH, rectangles)
      System.run(FRAMEBUFFER_PAINTER, FRAMEBUFFER_COMMAND_PATH)
      raise IOError, "sheng generation menu framebuffer became blank" unless unblank_framebuffer()
    ensure
      File.delete(FRAMEBUFFER_COMMAND_PATH) if File.exist?(FRAMEBUFFER_COMMAND_PATH)
      @draw_operations = []
      @dirty_top = nil
      @dirty_bottom = nil
    end
    if $logger.respond_to?(:debug)
      $logger.debug(
        "Sheng generation framebuffer presented #{operation_count} operations as " \
        "#{rectangles.length} native rectangles in #{(Time.now.to_f - started_at).round(3)}s."
      )
    end
  end
  def pixel(color)
    r, g, b = color
    case @fb_bpp
    when 16
      value = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
      [value].pack("v")
    when 24
      [b, g, r].pack("C3")
    else
      [b, g, r, 0].pack("C4")
    end
  end

  def clamp(value, min, max)
    return min if value < min
    return max if value > max

    value
  end

  def draw_rect(x, y, width, height, color)
    framebuffer_info()
    return if width <= 0 || height <= 0

    x = clamp(x, 0, @fb_width)
    y = clamp(y, 0, @fb_height)
    width = clamp(width, 0, @fb_width - x)
    height = clamp(height, 0, @fb_height - y)
    return if width <= 0 || height <= 0

    draw_operations() << [:rect, x, y, width, height, color]
    mark_framebuffer_dirty(y, height)
  end

  def draw_text_box(x, y, width, height, text, fg, bg, scale: FONT_SCALE, align: :left)
    framebuffer_info()
    return if width <= 0 || height <= 0

    x = clamp(x, 0, @fb_width)
    y = clamp(y, 0, @fb_height)
    width = clamp(width, 0, @fb_width - x)
    height = clamp([height, scale * 9].max, 0, @fb_height - y)
    return if width <= 0 || height <= 0
    return if height < scale * 9

    draw_operations() << [:text, x, y, width, height, [text.to_s, fg, bg, scale, align]]
    mark_framebuffer_dirty(y, height)
  end

  def draw_line(x0, y0, x1, y1, color, thickness = 3)
    framebuffer_info()
    x0 = clamp(x0, 0, @fb_width - 1)
    y0 = clamp(y0, 0, @fb_height - 1)
    x1 = clamp(x1, 0, @fb_width - 1)
    y1 = clamp(y1, 0, @fb_height - 1)
    steps = [(x1 - x0).abs, (y1 - y0).abs].max
    samples = [steps, MAX_LINE_SAMPLES].min
    samples = 1 if samples < 1
    index = 0
    while index <= samples
      x = x0 + (x1 - x0) * index / samples
      y = y0 + (y1 - y0) * index / samples
      draw_rect(x - thickness / 2, y - thickness / 2, thickness, thickness, color)
      index += 1
    end
  end

  def draw_chevron(cx, cy, direction, color, size = 12, thickness = 3)
    if direction == :up
      draw_line(cx - size, cy + size / 2, cx, cy - size / 2, color, thickness)
      draw_line(cx, cy - size / 2, cx + size, cy + size / 2, color, thickness)
    elsif direction == :down
      draw_line(cx - size, cy - size / 2, cx, cy + size / 2, color, thickness)
      draw_line(cx, cy + size / 2, cx + size, cy - size / 2, color, thickness)
    else
      draw_line(cx - size / 2, cy - size, cx + size / 2, cy, color, thickness)
      draw_line(cx + size / 2, cy, cx - size / 2, cy + size, color, thickness)
    end
  end

  def draw_power_icon(cx, cy, color, background = PANEL_BG)
    draw_rounded_rect(cx - 16, cy - 14, 32, 32, 16, color, background)
    draw_rounded_rect(cx - 13, cy - 11, 26, 26, 13, background, color, clear: false)
    draw_rect(cx - 6, cy - 16, 12, 18, background)
    draw_rect(cx - 1, cy - 19, 3, 20, color)
  end

  def animation_assets()
    "/etc/sheng-boot-animation"
  end

  # Share baked, antialiased artwork with the native animation. Decode once;
  # only the small logo is used during interactive menu redraws.
  def draw_animation_asset(name, x, y, source_size, extent)
    @animation_artwork ||= {}
    records = @animation_artwork[name]
    unless records
      data = File.read("#{animation_assets()}/#{name}.sfb")
      raise IOError, "invalid boot artwork" unless data[0, 4] == "SFB1" && (data.bytesize - 4) % 12 == 0
      count = (data.bytesize - 4) / 12
      raise IOError, "boot artwork exceeds painter budget" if count > MAX_FRAMEBUFFER_RECTANGLES
      records = []
      count.times do |index|
        record = data[4 + index * 12, 12]
        sx, sy, width, height = record[0, 8].unpack("v4")
        color = record[8, 4].unpack("C4")
        if width <= 0 || height <= 0 || sx + width > source_size || sy + height > source_size || color[3] != 0
          raise IOError, "invalid boot artwork rectangle"
        end
        records << [sx, sy, width, height, color[0, 3]]
      end
      @animation_artwork[name] = records
    end
    records.each do |sx, sy, width, height, color|
      left, top = sx * extent / source_size, sy * extent / source_size
      draw_rect(x + left, y + top,
        (sx + width) * extent / source_size - left,
        (sy + height) * extent / source_size - top, color)
    end
  end

  def panel_width()
    framebuffer_info()
    min_width = [PANEL_MIN_WIDTH, @fb_width].min
    max_width = [PANEL_MAX_WIDTH, @fb_width].min
    clamp(@fb_width - OUTER_MARGIN * 2, min_width, max_width)
  end

  def panel_x()
    framebuffer_info()
    (@fb_width - panel_width()) / 2
  end

  def rows_height(visible_count)
    visible_count * ROW_HEIGHT + [visible_count - 1, 0].max * ROW_GAP
  end

  def panel_height(visible_count)
    HEADER_HEIGHT + rows_height(visible_count) + FOOTER_HEIGHT
  end

  def panel_y(visible_count)
    framebuffer_info()
    [(@fb_height - panel_height(visible_count)) / 2, PANEL_MIN_Y].max
  end

  def content_x()
    panel_x() + PANEL_PADDING
  end

  def content_width()
    panel_width() - PANEL_PADDING * 2
  end

  def max_visible_generations()
    framebuffer_info()
    available = @fb_height - PANEL_MIN_Y * 2 - HEADER_HEIGHT - FOOTER_HEIGHT
    clamp((available + ROW_GAP) / (ROW_HEIGHT + ROW_GAP), 1, 8).to_i
  end

  def last_page_start(count, page_size)
    page_size = [page_size.to_i, 1].max
    start = 0
    start += page_size while start + page_size < count
    start
  end

  def visible_range(count, selected, page_start: nil)
    visible = [count, max_visible_generations()].min.to_i
    start =
      if count > visible
        if page_start.nil?
          derived_start = 0
          derived_start += visible while derived_start + visible <= selected
          derived_start
        else
          page_start.to_i
        end
      else
        0
      end
    start = clamp(start, 0, [count - 1, 0].max)
    [start, [start + visible, count].min]
  end

  def move_selection(selected, page_start, direction, count, page_size)
    return [0, 0] if count <= 1

    page_size = [page_size.to_i, 1].max
    page_start = page_start.to_i
    if direction == :down
      next_selected = (selected + 1) % count
      next_page =
        if next_selected == 0
          0
        elsif next_selected >= page_start + page_size
          page_start + page_size
        else
          page_start
        end
    else
      next_selected = (selected - 1) % count
      next_page =
        if selected == 0
          last_page_start(count, page_size)
        elsif next_selected < page_start
          [page_start - page_size, 0].max
        else
          page_start
        end
    end

    [next_selected, next_page]
  end

  def generation_parts(label, index)
    match = /NixOS\s+#(\d+)\s*\((.*)\)/i.match(label.to_s)
    number = match ? match[1] : (index + 1).to_s
    details = match ? match[2].to_s.strip : label.to_s.strip
    details = "SYSTEM PROFILE" if details.empty?
    ["Generation #{number}", details]
  end

  def generation_label(generation, index)
    generation.label().to_s
  rescue => error
    $logger.warn("Could not read NixOS generation label: #{error}")
    "NixOS ##{index + 1}"
  end

  def selection_count(selected, count)
    current = (selected + 1).to_s
    total = count.to_s
    current = "0#{current}" if current.length < 2
    total = "0#{total}" if total.length < 2
    "#{current} / #{total}"
  end

  def draw_panel(x, y, width, height)
    draw_rect(x, y, width, height, PANEL_BG)
  end

  def draw_rounded_rect(x, y, width, height, radius, color, background, clear: true)
    radius = [radius, width / 2, height / 2].min
    draw_rect(x, y, width, height, background) if clear
    draw_rect(x, y + radius, width, height - radius * 2, color)
    radius.times do |row|
      distance = radius - row - 0.5
      inset = radius - Math.sqrt(radius * radius - distance * distance)
      solid = inset.ceil
      draw_rect(x + solid, y + row, width - solid * 2, 1, color)
      draw_rect(x + solid, y + height - row - 1, width - solid * 2, 1, color)
      coverage = solid - inset
      edge = color.each_with_index.map { |value, i| (value * coverage + background[i] * (1 - coverage)).round }
      [y + row, y + height - row - 1].each do |edge_y|
        draw_rect(x + solid - 1, edge_y, 1, 1, edge)
        draw_rect(x + width - solid, edge_y, 1, 1, edge)
      end
    end
  end

  def row_width(scrollable)
    content_width() - (scrollable ? SCROLLBAR_GAP : 0)
  end

  def draw_generation_row(labels, index, selected, start, visible_count)
    row_y = panel_y(visible_count) + HEADER_HEIGHT +
      (index - start) * (ROW_HEIGHT + ROW_GAP)
    is_selected = index == selected
    bg = is_selected ? SELECT_BG : ROW_BG
    fg = is_selected ? SELECT_FG : NORMAL_FG
    width = row_width(labels.length > visible_count)
    title, details = generation_parts(labels[index], index)
    text_x = content_x() + 40
    text_width = width - 144

    # Dark rounded cards keep the snowflake's blue accents restrained.
    # Clear the old selection completely before drawing its replacement.
    border = is_selected ? PANEL_BORDER_COLOR : bg
    draw_rounded_rect(content_x(), row_y, width, ROW_HEIGHT, 32, border, PANEL_BG)
    if is_selected
      draw_rounded_rect(content_x() + 2, row_y + 2, width - 4, ROW_HEIGHT - 4,
        30, bg, border, clear: false)
    end
    if is_selected
      icon_x = content_x() + width - 68
      draw_rounded_rect(icon_x - 22, row_y + ROW_HEIGHT / 2 - 22,
        44, 44, 16, PANEL_BORDER_COLOR, bg)
      draw_chevron(icon_x, row_y + ROW_HEIGHT / 2, :right, TITLE_FG, 9, 3)
    end
    draw_text_box(
      text_x,
      row_y + 24,
      text_width,
      32,
      title,
      fg,
      bg
    )
    draw_text_box(
      text_x,
      row_y + 72,
      text_width,
      24,
      details,
      is_selected ? SELECT_MUTED_FG : MUTED_FG,
      bg,
      scale: SUBTITLE_FONT_SCALE
    )
  end

  def draw_selection_count(y, selected, count)
    width = 160
    x = content_x() + content_width() - width
    draw_rounded_rect(x, y + 35, width, 52, 26, CONTROL_BG, PANEL_BG)
    draw_text_box(x + 20, y + 47, width - 40, 28,
      selection_count(selected, count), MUTED_FG, CONTROL_BG,
      scale: SUBTITLE_FONT_SCALE, align: :center)
  end

  def draw_controls(footer_y)
    controls_y = footer_y + 142
    first_x = content_x() + (content_width() - 460) / 2
    second_x = first_x + 244

    [first_x, second_x].each do |x|
      draw_rounded_rect(x, controls_y - 32, 216, 64, 32, CONTROL_BG, PANEL_BG)
    end
    draw_chevron(first_x + 44, controls_y - 7, :up, NORMAL_FG, 9, 3)
    draw_chevron(first_x + 44, controls_y + 10, :down, NORMAL_FG, 9, 3)
    draw_text_box(first_x + 78, controls_y - 14, 110, 30,
      "Select", MUTED_FG, CONTROL_BG, scale: SUBTITLE_FONT_SCALE)

    draw_power_icon(second_x + 44, controls_y, NORMAL_FG, CONTROL_BG)
    draw_text_box(second_x + 78, controls_y - 14, 110, 30,
      "Boot", MUTED_FG, CONTROL_BG, scale: SUBTITLE_FONT_SCALE)
  end

  def draw_countdown(footer_y, remaining)
    label_y = footer_y + 26
    track_y = footer_y + 74
    width = content_width()
    status = remaining ? "Auto boot" : "Select a generation"
    value = remaining ? "#{remaining}s" : "Paused"
    color = remaining ? ACCENT : MUTED_FG

    draw_text_box(content_x(), label_y, width / 2, 28, status, color, PANEL_BG, scale: SUBTITLE_FONT_SCALE)
    draw_text_box(
      content_x() + width / 2,
      label_y,
      width / 2,
      28,
      value,
      color,
      PANEL_BG,
      scale: SUBTITLE_FONT_SCALE,
      align: :right
    )
    draw_rounded_rect(content_x(), track_y, width, 4, 2, CONTROL_BG, PANEL_BG)
    progress = remaining ? clamp(remaining, 0, timeout()) : 0
    fill_width = width * progress / [timeout(), 1].max
    if fill_width > 0
      draw_rounded_rect(content_x(), track_y, fill_width, 4, 2,
        ACCENT, CONTROL_BG, clear: false)
    end
  end

  def draw_scrollbar(count, visible_count, start_index, rows_y)
    return unless count > visible_count

    track_x = panel_x() + panel_width() - PANEL_PADDING - SCROLLBAR_WIDTH
    track_height = rows_height(visible_count)
    thumb_height = [track_height * visible_count / count, 48].max
    thumb_height = [thumb_height, track_height].min
    travel = track_height - thumb_height
    denominator = count - visible_count
    thumb_y = rows_y + (denominator > 0 ? travel * start_index / denominator : 0)

    draw_rect(track_x, rows_y, SCROLLBAR_WIDTH, track_height, PANEL_BG)
    draw_rounded_rect(track_x, thumb_y, SCROLLBAR_WIDTH, thumb_height,
      SCROLLBAR_WIDTH / 2, ACCENT, PANEL_BG)
  end

  def render_framebuffer(
    generations,
    selected,
    previous_selected: nil,
    page_start: nil,
    previous_page_start: nil,
    remaining: nil,
    previous_remaining: nil
  )
    started_at = Time.now.to_f
    $logger.debug("Sheng generation framebuffer render started.") if $logger.respond_to?(:debug)
    framebuffer_info()
    labels =
      if generations.empty?
        ["NixOS - Default"]
      else
        generations.each_with_index.map { |generation, index| generation_label(generation, index) }
      end
    start_index, end_index = visible_range(labels.length, selected, page_start: page_start)
    previous_start, previous_end =
      if previous_selected.nil?
        [nil, nil]
      else
        visible_range(labels.length, previous_selected, page_start: previous_page_start)
      end
    full_redraw = previous_selected.nil? ||
      previous_start != start_index ||
      previous_end != end_index
    visible_count = end_index - start_index
    x = panel_x()
    y = panel_y(visible_count)
    width = panel_width()
    height = panel_height(visible_count)
    rows_y = y + HEADER_HEIGHT
    footer_y = rows_y + rows_height(visible_count)
    title_scale = content_width() < 900 ? 4 : TITLE_FONT_SCALE
    brand_x = content_x() + 144
    count_width = 190

    if full_redraw
      draw_rect(0, 0, @fb_width, @fb_height, BG)
      draw_panel(x, y, width, height)
      draw_animation_asset("menu-logo", content_x(), y + 26, 112, 112)
      draw_text_box(
        brand_x,
        y + 35,
        content_width() - count_width - 144,
        48,
        "NixOS",
        TITLE_FG,
        PANEL_BG,
        scale: title_scale
      )
      draw_text_box(
        brand_x,
        y + 101,
        content_width() - 144,
        28,
        "Choose your system",
        MUTED_FG,
        PANEL_BG,
        scale: SUBTITLE_FONT_SCALE
      )
      draw_selection_count(y, selected, labels.length)
      index = start_index
      while index < end_index
        draw_generation_row(labels, index, selected, start_index, visible_count)
        index += 1
      end
      draw_scrollbar(labels.length, visible_count, start_index, rows_y)
      draw_controls(footer_y)
    elsif previous_selected != selected
      draw_generation_row(labels, previous_selected, selected, start_index, visible_count) if previous_selected
      draw_generation_row(labels, selected, selected, start_index, visible_count)
      draw_selection_count(y, selected, labels.length)
    end

    if full_redraw || previous_remaining != remaining
      draw_countdown(footer_y, remaining)
    end

    if $logger.respond_to?(:debug)
      $logger.debug(
        "Sheng generation framebuffer prepared #{draw_operations().length} operations in " \
        "#{(Time.now.to_f - started_at).round(3)}s."
      )
    end
    present_framebuffer()
    true
  rescue => error
    $logger.warn("Could not render sheng generation menu framebuffer: #{error}")
    @framebuffer_failed = true
    false
  end

  def render_console(generations, selected, remaining)
    labels =
      if generations.empty?
        ["NixOS - Default"]
      else
        generations.each_with_index.map { |generation, index| generation_label(generation, index) }
      end
    lines = ["NixOS Sheng", "", "Select a system generation", ""]
    labels.each_with_index do |label, index|
      marker = index == selected ? ">" : " "
      lines << "#{marker} #{label}"
    end
    lines << ""
    lines << "Volume +/- or Up/Down: select    Power or Enter: boot"
    lines << (remaining ? "Automatic boot in #{remaining}s" : "Automatic boot paused")
    console.write("\e[2J\e[H#{lines.join("\n")}\n")
    console.flush
  rescue => error
    $logger.warn("Could not render sheng generation menu console fallback: #{error}")
  end

  def render(
    generations,
    selected,
    previous_selected: nil,
    page_start: nil,
    previous_page_start: nil,
    remaining: nil,
    previous_remaining: nil
  )
    rendered = false
    unless @framebuffer_failed
      rendered = render_framebuffer(
        generations,
        selected,
        previous_selected: previous_selected,
        page_start: page_start,
        previous_page_start: previous_page_start,
        remaining: remaining,
        previous_remaining: previous_remaining
      )
    end
    unless rendered
      System.run("chvt", "3")
      @console_path = FALLBACK_CONSOLE_PATH
      render_console(generations, selected, remaining)
    end
  end

  def render_booting(label = "NixOS - Default", status = "Starting system")
    if @framebuffer_failed
      console.write("\e[2J\e[HNixOS Sheng\n\nStarting selected generation...\n")
      console.flush
      return
    end

    framebuffer_info()
    # The short handoff frame is from the same loop, not a separate loading
    # card. Match the C painter's exact sizing, placement and corner credit.
    span = [@fb_width, @fb_height].min
    density = span >= 1600 ? 2 : 1
    extent = 720 * [span, 800 * density].min / 800
    suffix = density == 2 ? "-hd" : ""
    draw_rect(0, 0, @fb_width, @fb_height, BG)
    draw_animation_asset("start#{suffix}-00", (@fb_width - extent) / 2,
      (@fb_height - extent) / 2, 720 * density, extent)
    draw_animation_asset("credit#{suffix}-00", @fb_width - extent,
      @fb_height - extent, 720 * density, extent)
    present_framebuffer()
  rescue => error
    $logger.warn("Could not render sheng generation menu boot status: #{error}")
  end

  def choose(switch_root)
    $logger.debug("Sheng generation menu initialization started.") if $logger.respond_to?(:debug)
    generations = Tasks::SwitchRoot::NixOSGeneration.generations()
    menu_length = generations.empty? ? 1 : generations.length
    page_size = [menu_length, max_visible_generations()].min.to_i
    selected = 0
    page_start = 0
    countdown_active = true
    activate_console()
    unblank_framebuffer()
    $logger.debug("Sheng generation menu console activated.") if $logger.respond_to?(:debug)
    set_console_echo(false)
    set_console_keyboard(false)
    suppress_console_logs()
    $logger.debug("Sheng generation menu input scan started.") if $logger.respond_to?(:debug)
    refresh_input_devices(force: true)
    input_held.clear
    wait_for_release(VOLUME_UP + VOLUME_DOWN + CONFIRM)
    $logger.debug("Sheng generation menu input ready.") if $logger.respond_to?(:debug)
    deadline = monotonic_time() + timeout()
    last_selected = nil
    last_page_start = nil
    last_remaining = nil
    up_was_pressed = false
    down_was_pressed = false
    up_pressed_time = 0.0
    up_last_repeat = 0.0
    down_pressed_time = 0.0
    down_last_repeat = 0.0
    manual_selection = false

    loop do
      remaining = countdown_active ? countdown_remaining(deadline) : nil
      needs_redraw = (selected != last_selected) ||
        (page_start != last_page_start) ||
        (remaining != last_remaining)

      if needs_redraw
        render(
          generations,
          selected,
          previous_selected: last_selected,
          page_start: page_start,
          previous_page_start: last_page_start,
          remaining: remaining,
          previous_remaining: last_remaining
        )
        last_selected = selected
        last_page_start = page_start
        last_remaining = remaining
      end

      input_action = poll_input_action(0.01)
      up_pressed = input_held?(VOLUME_UP)
      down_pressed = input_held?(VOLUME_DOWN)

      action_up = input_action == :up
      action_down = input_action == :down
      confirm_pressed = input_action == :confirm
      now_t = monotonic_time()

      if up_pressed
        if !up_was_pressed
          up_pressed_time = now_t
          up_last_repeat = now_t
          action_up = true
        elsif navigation_repeat_due?(up_pressed_time, up_last_repeat, now_t)
          action_up = true
          up_last_repeat = now_t
        end
      end

      if down_pressed
        if !down_was_pressed
          down_pressed_time = now_t
          down_last_repeat = now_t
          action_down = true
        elsif navigation_repeat_due?(down_pressed_time, down_last_repeat, now_t)
          action_down = true
          down_last_repeat = now_t
        end
      end

      if action_up
        countdown_active = false
        manual_selection = true
        selected, page_start = move_selection(
          selected, page_start, :up, menu_length, page_size
        )
      elsif action_down
        countdown_active = false
        manual_selection = true
        selected, page_start = move_selection(
          selected, page_start, :down, menu_length, page_size
        )
      elsif confirm_pressed
        manual_selection = true
        wait_for_release(CONFIRM)
        break
      elsif countdown_active && monotonic_time() >= deadline
        break
      end

      if (action_up || action_down) && $logger.respond_to?(:debug)
        $logger.debug(
          "Sheng generation selection moved to #{selected}, page starts at #{page_start}."
        )
      end

      up_was_pressed = up_pressed
      down_was_pressed = down_pressed
    end

    chosen_generation =
      if generations.empty?
        Tasks::SwitchRoot::NixOSGeneration.new(switch_root.default_selection_path())
      else
        generations[selected]
      end

    set_console_keyboard(true)
    restore_console_logs()
    set_console_echo(true)
    # The caller starts the native loop immediately. Avoid an extra Ruby
    # raster pass on the timed switch_root path while animation is enabled.
    unless ShengBootAnimation.enabled?
      render_booting(generation_label(chosen_generation, selected))
    end
    [chosen_generation, manual_selection]
  end
end

class Tasks::SwitchRoot
  def selected_generation()
    return @selected_generation if @selected_generation

    efi_boot = ShengHeadlessGenerationMenu.efi_boot?()
    pending_generation = ShengHeadlessGenerationMenu.consume_pending_selection(self) unless efi_boot
    # A valid pending choice is an explicit normal boot request, including on
    # legacy systems whose menu reboot did not write force-normal-once.
    ShengEarlyChargeGuard.commit_boot_mode("normal") if pending_generation
    ShengEarlyChargeGuard.wait_if_critical()
    charger_boot = ShengEarlyChargeGuard.charger_mode?()
    ShengEarlyChargeGuard.commit_boot_mode(charger_boot ? "charger" : "normal")
    ShengEarlyChargeGuard.prepare_offline_charging_handoff() if charger_boot
    wants_menu = !charger_boot

    if pending_generation
      @selected_generation = pending_generation
      ShengBootAnimation.start("start")
    elsif wants_menu && efi_boot
      @selected_generation = ShengHeadlessGenerationMenu.efi_generation() ||
        (NixOSGeneration.default_generation().exist?() ?
          NixOSGeneration.default_generation() : NixOSGeneration.new(default_selection_path()))
      ShengBootAnimation.start("start")
    elsif wants_menu &&
       ShengHeadlessStage1.enabled? &&
       ShengHeadlessGenerationMenu.enabled?
      ShengBootAnimation.stop()
      ShengHeadlessGenerationMenu.consume_request()
      @selected_generation, manual_selection = ShengHeadlessGenerationMenu.choose(self)
      ShengBootAnimation.start("start")
      if manual_selection
        ShengHeadlessGenerationMenu.reboot_with_pending_selection(@selected_generation)
      end
    elsif wants_menu && !ShengHeadlessStage1.enabled?
      ShengBootAnimation.stop()
      Tasks::Splash.instance.quit("Continuing to recovery menu")
      @selected_generation = choose_generation()
    else
      ShengBootAnimation.stop()
      @selected_generation = NixOSGeneration.new(default_selection_path())
      if will_kexec?()
        Tasks::Splash.instance.quit("Rebooting in generation kernel", sticky: true)
      else
        Tasks::Splash.instance.quit("Continuing to stage-2")
      end
    end
    @selected_generation
  end
end
