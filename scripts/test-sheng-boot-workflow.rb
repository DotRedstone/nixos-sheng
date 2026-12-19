#!/usr/bin/env ruby
# 单文件变更也必须独立命中。使用原始 YAML，避免同批 Nix 文件替 ESP 源码触发构建。
require "yaml"

workflow = YAML.safe_load_file(File.expand_path("../.github/workflows/sheng-uboot-efi-bootimg.yml", __dir__))
# Psych 按 YAML 1.1 解析未加引号的 on。
events = workflow.fetch("on") { workflow.fetch(true) }
errors = []
%w[push pull_request].each do |event|
  filters = events.fetch(event)
  paths = filters.fetch("paths")
  %w[c h].each do |ext|
    path = "nixos/packages/sheng-uboot-esp.#{ext}"
    errors << "#{event} missing #{path}" unless paths.include?(path)
  end
end
errors << "push missing sheng" unless events.fetch("push").fetch("branches").include?("sheng")
events.fetch("workflow_dispatch")
steps = workflow.fetch("jobs").fetch("build-efi-boot-image").fetch("steps")
unless steps.any? { |step| step["run"]&.include?("./nixos#shengUbootAndroidDirectV4ProbeBootimg") }
  errors << "DirectV4 build step missing"
end
abort errors.join("\n") unless errors.empty?
puts "PASS DirectV4 push/sheng and pull_request for ESP .c and .h, workflow_dispatch and build target"
