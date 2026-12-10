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
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};
      qt = pkgs.qt6;

      # libghostty-vt 1.0.x requires Zig 0.17.x.
      zig = pkgs.zig_0_17;

      qtLibs = [ qt.qtbase qt.qtsvg qt.qtwayland ];

      buildCommit = if self ? shortRev then self.shortRev else "dirty";

      matute = pkgs.stdenv.mkDerivation {
        pname = "matute";
        version = "1.0.0";
        src = pkgs.lib.cleanSource ./.;

        nativeBuildInputs = [ pkgs.cmake pkgs.ninja pkgs.pkg-config zig qt.wrapQtAppsHook ];
        buildInputs = qtLibs ++ [ pkgs.tomlplusplus ];

        # Zig's own setup hook would try to run `zig build`; we drive it from CMake.
        dontUseZigBuild = true;
        dontUseZigCheck = true;
        dontUseZigInstall = true;

        cmakeFlags = [
          "-DCMAKE_BUILD_TYPE=Release"
          "-DMATUTE_GHOSTTY_SRC=${ghostty-vt-src}"
          "-DMATUTE_GHOSTTY_DEPS=${ghostty-vt-deps}"
          "-DMATUTE_BUILD_COMMIT=${buildCommit}"
          "-DMATUTE_BUILD_TESTS=OFF"
        ];

        # Zig needs a writable, empty global cache inside the sandbox.
        preConfigure = ''
          export ZIG_GLOBAL_CACHE_DIR=$TMPDIR/zig-cache
          export ZIG_LOCAL_CACHE_DIR=$TMPDIR/zig-local-cache
        '';

        meta = {
          description = "Terminal environment for working with coding agents";
          license = pkgs.lib.licenses.gpl3Only;
          platforms = [ "x86_64-linux" ];
          mainProgram = "matute";
        };
      };
    in
    {
      packages.${system}.default = matute;

      apps.${system} = {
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

      devShells.${system}.default = pkgs.mkShell {
        packages = qtLibs ++ [
          pkgs.tomlplusplus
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
}
