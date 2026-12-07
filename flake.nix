{
  description = "Virtual-FPGA-Lab dev environment (QEMU build + run)";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};
    in {
      devShells.${system}.default = pkgs.mkShell {
        nativeBuildInputs = with pkgs; [
          # build tooling
          python3
          meson
          ninja
          pkg-config
          flex
          bison
          dtc
          perl
          gnumake
          git
          ccache
          verilator

          # debugging
          gdb
        ];

        buildInputs = with pkgs; [
          # required
          glib
          pixman
          zlib
          zstd

          # networking: -nic user / -netdev user
          libslirp

          # host features
          libcap_ng
          libseccomp
          libaio
          liburing
          numactl
          attr
          libuuid

          # images / compression
          bzip2
          lzo
          snappy
          curl

          # UI (optional, -display gtk/sdl/vnc)
          gtk3
          SDL2
          SDL2_image
          vte
          libepoxy
          libdrm
          mesa
          ncurses
          libjpeg
          libpng
          cyrus_sasl
          gnutls
          libusb1
          usbredir
          virglrenderer
          spice
          spice-protocol
          alsa-lib
          libpulseaudio
          pipewire
        ];

        # Avoid NixOS hardening flags interfering with QEMU's own -D_FORTIFY_SOURCE etc.
        hardeningDisable = [ "all" ];

        shellHook = ''
          echo "Virtual-FPGA-Lab dev shell"
          echo "  build qemu: scripts/build-qemu.sh"
          echo "  run vm:     scripts/run-vm.sh --help"
        '';
      };
    };
}
