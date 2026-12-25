# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba
{
  description = "Matute: a terminal environment for working with coding agents";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

    # libghostty-vt is released separately from the Ghostty app (vt-X.Y.Z tags).
    # The source tarball and its dependency tarball must be the same version.
    # Keep in sync with GHOSTTY_VT_VERSION in third_party/ghostty/CMakeLists.txt.
    ghostty-vt-src = {
      url = "https://release.files.ghostty.org/libghostty-vt/1.0.2/libghostty-vt-1.0.2.tar.gz";
      flake = false;
    };

    # Zig packages libghostty-vt needs, prefetched so the Nix sandbox never
    # downloads anything (passed to `zig build --system`).
    ghostty-vt-deps = {
      url = "https://release.files.ghostty.org/libghostty-vt/1.0.2/libghostty-vt-1.0.2-deps.tar.gz";
      flake = false;
    };
  };

  outputs = { self, nixpkgs, ghostty-vt-src, ghostty-vt-deps }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      forAllSystems = f: nixpkgs.lib.genAttrs systems (system: f (perSystem nixpkgs.legacyPackages.${system}));

      # Everything that depends on the target system: the package and the devShell.
      perSystem = pkgs:
        let
          qt = pkgs.qt6;

          # libghostty-vt 1.0.x requires Zig 0.17.x.
          zig = pkgs.zig_0_17;

          qtLibs = [ qt.qtbase qt.qtsvg qt.qtwayland qt.qtwebsockets ];

          # nixpkgs still ships toml++ 3.4.0, whose table-header parser hands a
          # bad first key character (`[!`, `[` + newline) to parse_key(), which
          # asserts in Debug and is a __builtin_assume (UB) in Release. 3.5.1
          # rejects it with a parse error. Drop this once nixpkgs has >= 3.5.1.
          # Matute only uses the headers, so tests and examples are skipped, and
          # nixpkgs' 3.4.0-only examples patch is dropped.
          tomlplusplus = pkgs.tomlplusplus.overrideAttrs (_: {
            version = "3.5.1";

            src = pkgs.fetchFromGitHub {
              owner = "marzer";
              repo = "tomlplusplus";
              tag = "v3.5.1";
              hash = "sha256-I10kkBxE5h052ZN2MfZVguk23XCxO/vQCeDkEXAcpto=";
            };

            patches = [ ];
            mesonFlags = [ "-Dbuild_tests=false" "-Dbuild_examples=false" ];
            doCheck = false;
          });

          # QR Code generator 1.8.0 (MIT): two C++ files compiled into
          # matutectl (third_party/qrcodegen), for `matutectl web --qr`.
          qrcodegenSrc = pkgs.fetchFromGitHub {
            owner = "nayuki";
            repo = "QR-Code-generator";
            tag = "v1.8.0";
            hash = "sha256-aci5SFBRNRrSub4XVJ2luHNZ2pAUegjgQ6pD9kpkaTY=";
          };

          # libghostty-vt as its own derivation, so the Zig build (most of the
          # package's build time) is reused across Matute changes and only runs
          # again when the tarballs, Zig or nixpkgs change. Same flags as
          # third_party/ghostty/CMakeLists.txt uses for a Release build.
          libghostty-vt = pkgs.stdenv.mkDerivation {
            pname = "libghostty-vt";
            version = pkgs.lib.fileContents "${ghostty-vt-src}/LIB_VERSION";
            src = ghostty-vt-src;
            nativeBuildInputs = [ zig ];

            # Zig's own setup hook would run `zig build` with its flags; the
            # build phase below passes ours.
            dontUseZigBuild = true;
            dontUseZigCheck = true;
            dontUseZigInstall = true;

            dontConfigure = true;
            dontInstall = true;

            # Zig needs a writable, empty global cache inside the sandbox.
            # baseline: packages may run on any CPU of the platform (and binary
            # caches share them), so never compile for the build host's.
            buildPhase = ''
              runHook preBuild
              export ZIG_GLOBAL_CACHE_DIR=$TMPDIR/zig-cache
              export ZIG_LOCAL_CACHE_DIR=$TMPDIR/zig-local-cache

              zig build \
                --prefix $out \
                --system ${ghostty-vt-deps} \
                -Doptimize=ReleaseFast \
                -Dcpu=baseline

              runHook postBuild
            '';
          };

          buildCommit = if self ? shortRev then self.shortRev else "dirty";

          matute = pkgs.stdenv.mkDerivation {
            pname = "matute";
            version = "2.8.0";
            src = pkgs.lib.cleanSource ./.;

            nativeBuildInputs = [ pkgs.cmake pkgs.ninja pkgs.pkg-config qt.wrapQtAppsHook ];
            buildInputs = qtLibs ++ [ tomlplusplus ];

            cmakeFlags = [
              "-DCMAKE_BUILD_TYPE=Release"
              "-DMATUTE_GHOSTTY_PREFIX=${libghostty-vt}"
              "-DMATUTE_QRCODEGEN_SRC=${qrcodegenSrc}"
              "-DMATUTE_BUILD_COMMIT=${buildCommit}"
              "-DMATUTE_BUILD_TESTS=OFF"
            ];

            # wrapQtAppsHook prefixes QT_PLUGIN_PATH, XDG_DATA_DIRS etc. with
            # Matute's own paths, and the shells in its panes would inherit
            # them (a program with another Qt then loads Matute's plugins).
            # Tell the daemon what was added, as "NAME=value;NAME=value", so
            # it takes that out of a pane's environment again
            # (stripWrapperEnvironment in src/daemon/pane.cpp). Runs after the
            # hook collected its arguments and before it wraps.
            preFixup = ''
              matuteWrapperEnv=""

              for ((i = 0; i < ''${#qtWrapperArgs[@]}; i++)); do
                if [[ ''${qtWrapperArgs[i]} == --prefix ]]; then
                  matuteWrapperEnv+="''${qtWrapperArgs[i+1]}=''${qtWrapperArgs[i+3]};"
                fi
              done

              qtWrapperArgs+=(--set MATUTE_WRAPPER_ENV "$matuteWrapperEnv")
            '';

            meta = {
              description = "Terminal environment for working with coding agents";
              license = pkgs.lib.licenses.gpl3Only;
              platforms = systems;
              mainProgram = "matute";
            };
          };
        in
        {
          package = matute;
          inherit libghostty-vt;

          apps = {
            default = {
              type = "app";
              program = "${matute}/bin/matute";
            };

            # Same as ./run.sh from a checkout: incremental debug build + dev daemon.
            dev = {
              type = "app";
              program = toString (pkgs.writeShellScript "matute-dev" ''
                exec ./run.sh "$@"
              '');
            };
          };

          devShell = pkgs.mkShell {
            packages = qtLibs ++ [
              tomlplusplus
              pkgs.cmake
              pkgs.ninja
              pkgs.pkg-config
              zig
              pkgs.gdb
              pkgs.clang-tools
              pkgs.llvmPackages.clang
              pkgs.llvmPackages.compiler-rt
              pkgs.python3
            ];

            MATUTE_GHOSTTY_SRC = "${ghostty-vt-src}";
            MATUTE_GHOSTTY_DEPS = "${ghostty-vt-deps}";
            MATUTE_QRCODEGEN_SRC = "${qrcodegenSrc}";

            # The cc wrapper's fortify hardening silently adds -O2 to every
            # compile, turning the Debug (ASan/UBSan) build into an optimized one:
            # 2-3x slower to compile and worse to debug. ASan already catches
            # what fortify would in dev builds; the package keeps fortify.
            hardeningDisable = [ "fortify" "fortify3" ];

            # Make the Wayland platform plugin, SVG image plugin etc. visible to
            # unwrapped dev binaries.
            shellHook = ''
              export QT_PLUGIN_PATH="${pkgs.lib.makeSearchPath qt.qtbase.qtPluginPrefix qtLibs}''${QT_PLUGIN_PATH:+:$QT_PLUGIN_PATH}"
            '';
          };
        };
    in
    {
      packages = forAllSystems (p: { default = p.package; libghostty-vt = p.libghostty-vt; });
      apps = forAllSystems (p: p.apps);
      devShells = forAllSystems (p: { default = p.devShell; });

      # For NixOS / home-manager configs: `nixpkgs.overlays = [ matute.overlays.default ];`
      # then `pkgs.matute`.
      overlays.default = final: prev: {
        matute = self.packages.${prev.stdenv.hostPlatform.system}.default;
      };
    };
}
