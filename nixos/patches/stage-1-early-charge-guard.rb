# ---
# Module: Early Charge Guard
# Description: Keep critically low batteries out of the full userspace boot
# Scope: Patch
# ---

module ShengEarlyChargeGuard
  extend self

  # Qualcomm PON encodes trigger sources in the low byte. A power-key bit wins
  # over USB_CHG so booting normally while connected is never forced offline.
  PON_USB_CHG = 1 << 4
  PON_KPDPWR_N = 1 << 7
  # A normal reboot while USB power is present can expose the same USB_CHG PON
  # bit as a real charger insertion. Stage 2 writes this one-shot marker before
  # rebooting. Stage 1 observes and caches it because charger_mode? is evaluated
  # more than once during root selection. It leaves the marker for older stage-2
  # generators, which do not understand BOOT_MODE_PATH, to consume.
  NORMAL_REBOOT_MARKER_PATH = "/mnt/var/lib/sheng-offline-charging/force-normal-once"
  # Stage 2 must not rediscover the mode from PON after stage 1 has selected a
  # generation. /run is carried over switch_root along with the boot UI control
  # files, so this is the per-boot authority rather than persistent state.
  BOOT_MODE_PATH = "/run/sheng-boot-ui.mode"
  EFI_BOOT_REASON_GUID = "f14997e2-2327-432f-9f1c-115399fbe7a7"

  def config()
    Configuration["sheng_early_charge_guard"] || {}
  end

  def enabled?()
    config()["enable"] == true
  end

  def critical_capacity()
    (config()["critical_capacity"] || 2).to_i
  end

  def boot_capacity()
    (config()["boot_capacity"] || 5).to_i
  end

  def max_wait_seconds()
    [(config()["max_wait_seconds"] || 30).to_i, 0].max
  end

  def cmdline_value(key)
    prefix = "#{key}="
    argument = System.cmdline().find { |item| item.start_with?(prefix) }
    argument ? argument[prefix.length..-1].delete('"') : nil
  end

  def bootconfig_value(key)
    return nil unless File.exist?("/proc/bootconfig")

    pattern = /^\s*#{Regexp.escape(key)}\s*=\s*"?([^"\s]+)"?\s*$/
    File.read("/proc/bootconfig").each_line do |line|
      match = line.match(pattern)
      return match[1] if match
    end
    nil
  rescue
    nil
  end

  def boot_value(key)
    cmdline_value(key) || bootconfig_value(key) || efi_boot_value(key)
  end

  def efi_boot_reason_path()
    "/sys/firmware/efi/efivars/ShengBootReason-#{EFI_BOOT_REASON_GUID}"
  end

  def efi_boot_value(key)
    return nil unless ["bootinfo.pureason", "androidboot.mode"].include?(key)
    path = efi_boot_reason_path()
    unless File.exist?(path)
      return nil unless File.directory?("/sys/firmware/efi")
      directory = File.dirname(path)
      Dir.mkdir(directory) unless File.directory?(directory)
      System.run("mount", "-t", "efivarfs", "efivarfs", directory)
    end
    # efivarfs prefixes variable data with four attribute bytes.
    data = File.read(path)
    return nil if data.length < 5 || data.length > 132
    value = data[4..-1].split("\0", 2)[0]
    match = value.match(/\A#{Regexp.escape(key)}=([^\s\0]{1,63})\z/)
    match && match[1]
  rescue
    nil
  end

  def charger_power_on_reason?(value)
    return false if value.nil? || value.empty?()

    reason = Integer(value, 0)
    pon = reason & 0xff
    (pon & PON_USB_CHG) != 0 && (pon & PON_KPDPWR_N) == 0
  rescue ArgumentError, TypeError
    false
  end

  def normal_reboot_marker_path()
    NORMAL_REBOOT_MARKER_PATH
  end

  def boot_mode_path()
    BOOT_MODE_PATH
  end

  def boot_mode()
    return @boot_mode if @boot_mode

    value = File.read(boot_mode_path()).strip
    @boot_mode = value if value == "normal" || value == "charger"
    @boot_mode
  rescue
    nil
  end

  def commit_boot_mode(mode)
    raise ArgumentError, "invalid Sheng boot mode: #{mode}" unless ["normal", "charger"].include?(mode)
    raise "Sheng boot mode is already committed" if boot_mode() && boot_mode() != mode

    path = boot_mode_path()
    temporary = "#{path}.tmp"
    File.write(temporary, "#{mode}\n")
    File.rename(temporary, path)
    @boot_mode = mode
    $logger.info("Sheng boot decision: #{mode}")
    mode
  end

  def normal_reboot_requested?()
    return @normal_reboot_requested if @normal_reboot_requested_checked

    marker_path = normal_reboot_marker_path()
    # SwitchRoot can probe charger_mode? before the root filesystem has been
    # mounted at /mnt. A missing parent then is not a negative answer: caching
    # it would permanently classify a USB-connected normal reboot as charger
    # mode. Wait until the persistent marker directory is visible.
    return false unless File.directory?(File.dirname(marker_path))

    @normal_reboot_requested_checked = true
    @normal_reboot_requested = File.exist?(marker_path)
    @normal_reboot_requested
  rescue Errno::ENOENT
    @normal_reboot_requested = false
  rescue
    false
  end

  def power_key_power_on_reason?(value)
    return false if value.nil? || value.empty?()

    reason = Integer(value, 0)
    ((reason & 0xff) & PON_KPDPWR_N) != 0
  rescue ArgumentError, TypeError
    false
  end

  def charger_mode?()
    mode = boot_mode()
    return mode == "charger" unless mode.nil?()
    return false if normal_reboot_requested?()
    return false if boot_value("androidboot.force_normal_boot") == "1"
    pureason = boot_value("bootinfo.pureason")
    return false if power_key_power_on_reason?(pureason)
    return true if boot_value("androidboot.mode").to_s.downcase == "charger"

    charger_power_on_reason?(pureason)
  rescue
    false
  end

  def interactive_boot_safe?()
    !charger_mode?()
  end

  def power_supply_type(path)
    File.read(File.join(path, "type")).strip
  rescue
    ""
  end

  def battery_capacity()
    Dir.glob("/sys/class/power_supply/*").each do |path|
      next unless power_supply_type(path) == "Battery"

      capacity_path = File.join(path, "capacity")
      next unless File.exist?(capacity_path)

      return File.read(capacity_path).strip.to_i
    rescue
      next
    end

    nil
  end

  def external_power_online?()
    battery_is_charging = false

    Dir.glob("/sys/class/power_supply/*").each do |path|
      if power_supply_type(path) == "Battery"
        status = File.read(File.join(path, "status")).strip
        battery_is_charging = true if status == "Charging" || status == "Full"
        next
      end

      online_path = File.join(path, "online")
      return true if File.exist?(online_path) && File.read(online_path).strip == "1"
    rescue
      next
    end

    battery_is_charging
  end

  def saved_backlights()
    @saved_backlights ||= {}
  end

  def blank_display()
    Dir.glob("/sys/class/backlight/*/brightness").each do |path|
      saved_backlights[path] = File.read(path).strip unless saved_backlights.key?(path)
      File.write(path, "0\n")
    rescue
    end

    Dir.glob("/sys/class/graphics/fb*/blank").each do |path|
      File.write(path, "1\n")
    rescue
    end
  end

  def restore_display()
    saved_backlights.each do |path, brightness|
      File.write(path, "#{brightness}\n") if File.exist?(path)
    rescue
    end

    Dir.glob("/sys/class/graphics/fb*/blank").each do |path|
      File.write(path, "0\n")
    rescue
    end
  end

  def prepare_offline_charging_handoff()
    return if @offline_charging_handoff_prepared

    # A framebuffer blank alone leaves an initrd painter alive. Stop it before
    # the stage-2 charging monitor gets the framebuffer, otherwise the two
    # independent writers can alternate frames during switch_root.
    # This patch runs in Mobile NixOS's stage-1 task context, which does not
    # expose Kernel#defined?.  Ask Object about the optional animation module
    # instead so a charger boot can always complete its handoff.
    ShengBootAnimation.stop() if Object.const_defined?(:ShengBootAnimation)
    Dir.glob("/sys/class/graphics/fb*/blank").each do |path|
      File.write(path, "1\n")
    rescue
    end
    @offline_charging_handoff_prepared = true
    $logger.info("Charger boot: handing off to the offline charging target with the framebuffer blanked.")
  end

  def wait_for_battery()
    15.times do
      capacity = battery_capacity()
      return capacity unless capacity.nil?
      sleep(1)
    end

    nil
  end

  def wait_for_external_power()
    15.times do
      return true if external_power_online?()
      sleep(1)
    end

    false
  end

  def wait_if_critical()
    return unless enabled?

    # Charger boots continue into a deliberately small stage-2 target which
    # can draw the battery UI and handle the power key. Keeping them here made
    # a critically low tablet look dead until it reached boot_capacity.
    if charger_mode?()
      $logger.info("Early charge guard: charger boot detected; handing off to low-power userspace.")
      return
    end

    capacity = wait_for_battery()
    if capacity.nil?
      $logger.warn("Early charge guard: battery capacity is unavailable; continuing boot.")
      return
    end
    return if capacity > critical_capacity()

    unless wait_for_external_power()
      $logger.warn("Early charge guard: battery is at #{capacity}% but external power is offline; continuing boot.")
      return
    end

    $logger.info(
      "Early charge guard: battery is at #{capacity}%; charging with the display off until #{boot_capacity()}% " \
      "(for at most #{max_wait_seconds()} seconds)."
    )
    ShengBootAnimation.stop() if Object.const_defined?(:ShengBootAnimation)
    blank_display()
    last_report = nil
    offline_checks = 0
    elapsed = 0
    target_reached = false

    loop do
      capacity = battery_capacity()
      if capacity && capacity >= boot_capacity()
        target_reached = true
        break
      end

      if elapsed >= max_wait_seconds()
        $logger.warn(
          "Early charge guard: pre-charge timed out at #{capacity || "unknown"}%; continuing boot so userspace charging can start."
        )
        break
      end

      if external_power_online?()
        offline_checks = 0
      else
        offline_checks += 1
        if offline_checks >= 3
          $logger.warn("Early charge guard: charger disconnected while battery is critical; powering off.")
          System.run("poweroff", "-f")
          sleep(60)
        end
      end

      if capacity != last_report
        $logger.info("Early charge guard: battery capacity is #{capacity || "unknown"}%.")
        last_report = capacity
      end
      sleep(5)
      elapsed += 5
    end

    $logger.info("Early charge guard: battery reached #{capacity}%; continuing boot.") if target_reached
    # Both paths leave stage-1 and continue into the graphical system. Restore
    # what we blanked even for a charger-mode boot that reached the threshold;
    # otherwise the successful boot can inherit a black panel.
    restore_display()
  end
end
