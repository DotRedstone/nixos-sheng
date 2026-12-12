# ---
# Module: Sheng USB Live Profile
# Description: Keeps the USB controller available for Live root storage in stage-1.
# Scope: System
# ---

{ lib, ... }:

{
  mobile.boot.stage-1.usb.enable = lib.mkForce false;
}
