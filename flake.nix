{
  description = "openstage — reproducible C++20 audio development environment";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
  };

  outputs = { self, nixpkgs }:
    let
      supportedSystems = [ "x86_64-linux" "aarch64-linux" ];
      eachSystem = f:
        nixpkgs.lib.genAttrs supportedSystems
          (system: f nixpkgs.legacyPackages.${system});
    in
    {
      devShells = eachSystem (pkgs: {
        default = pkgs.mkShell {
          packages = with pkgs; [
            gcc
            clang
            cmake
            ninja
            pkg-config
            git
            gdb
            sfizz
            lv2
            lv2lint
            libsndfile
            jack2
            pipewire
            pipewire.jack
          ];

          shellHook = ''
            echo "openstage dev shell"
            echo "  compiler: $(c++ --version | head -n 1)"
            echo "  cmake:    $(cmake --version | head -n 1)"
            echo "  ninja:    $(ninja --version)"
            echo "  build:    cmake -B build -G Ninja -DOPENSTAGE_ENABLE_SANITIZERS=ON"
          '';
        };
      });

      packages = eachSystem (pkgs: {
        default = pkgs.stdenv.mkDerivation {
          pname = "openstage";
          version = "0.1.0";
          src = self;
          nativeBuildInputs = with pkgs; [ cmake ninja pkg-config git ];
          buildInputs = with pkgs; [ sfizz libsndfile jack2 lv2 ];
          cmakeFlags = [ "-DOPENSTAGE_BUILD_TESTS=OFF" ];
          meta = with pkgs.lib; {
            description = "Open-source stage keyboard and DSP engine";
            license = licenses.gpl3Plus;
            platforms = supportedSystems;
          };
        };
      });
    };
}
