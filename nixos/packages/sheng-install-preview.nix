# ---
# Module: Sheng Install Plan Preview Package
# Description: Packages the read-only GTK installation plan viewer
# Scope: System
# ---

{ stdenvNoCC
, lib
, python3
, gtk4
, libadwaita
, gobject-introspection
, wrapGAppsHook4
, makeWrapper
, desktop-file-utils
, dbus
, util-linux
, xvfb-run
}:

let
  python = python3.withPackages (ps: [ ps.pygobject3 ]);
  desktopFile = "io.github.DotRedstone.ShengInstallPreview.desktop";
in
stdenvNoCC.mkDerivation {
  pname = "sheng-install-preview";
  version = "1";
  src = ./sheng-install-preview;
  meta.mainProgram = "sheng-install-preview";

  nativeBuildInputs = [ gobject-introspection wrapGAppsHook4 makeWrapper desktop-file-utils ];
  buildInputs = [ gtk4 libadwaita ];
  dontWrapGApps = true;
  dontBuild = true;

  doCheck = true;
  nativeCheckInputs = [ dbus xvfb-run ];
  checkPhase = ''
    runHook preCheck
    ${python}/bin/python3 -m unittest -v
    desktop-file-validate ${desktopFile}
    XDG_CACHE_HOME="$TMPDIR/cache" XDG_CONFIG_HOME="$TMPDIR/config" \
      XDG_DATA_DIRS="$GSETTINGS_SCHEMAS_PATH" \
      GTK_A11Y=none GDK_BACKEND=x11 GSK_RENDERER=cairo G_DEBUG=fatal-criticals \
      dbus-run-session --config-file=${dbus}/share/dbus-1/session.conf -- \
      xvfb-run -a ${python}/bin/python3 gtk_smoke.py
    runHook postCheck
  '';

  installPhase = ''
    runHook preInstall
    install -Dm644 -t "$out/share/sheng-install-preview" preview.py plan.py storage_snapshot.py sample.json style.css
    install -Dm644 -t "$out/share/applications" ${desktopFile}
    runHook postInstall
  '';

  postFixup = ''
    makeWrapper ${python}/bin/python3 "$out/bin/sheng-install-preview" \
      --add-flags "$out/share/sheng-install-preview/preview.py" \
      "''${gappsWrapperArgs[@]}"
    makeWrapper ${python3}/bin/python3 "$out/bin/sheng-storage-snapshot" \
      --add-flags "$out/share/sheng-install-preview/storage_snapshot.py" \
      --prefix PATH : ${lib.makeBinPath [ util-linux ]}
  '';
}
