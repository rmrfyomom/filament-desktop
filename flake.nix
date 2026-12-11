{
  description = "Filament Desktop: a 3D desktop shell and Wayland compositor rendered with Filament";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.11";

  outputs = { self, nixpkgs }:
    let
      systems = [ "aarch64-linux" "x86_64-linux" ];
      forAll = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
      # only what the build needs: unrelated edits (README, nix/iso.nix, ...) don't rebuild it
      src = nixpkgs.lib.fileset.toSource {
        root = ./.;
        fileset = nixpkgs.lib.fileset.unions [ ./CMakeLists.txt ./cmake ./materials ./src ./assets/textures ];
      };
      iso = system: nixpkgs.lib.nixosSystem {
        inherit system;
        modules = [ self.nixosModules.default ./nix/iso.nix ];
      };
    in
    {
      packages = forAll (pkgs: rec {
        filament = pkgs.callPackage ./nix/filament.nix { };
        filament-desktop = pkgs.callPackage ./nix/package.nix { inherit filament src; };
        default = filament-desktop;
      });

      # nix develop: everything to build the compositor by hand (cmake -B build -G Ninja)
      devShells = forAll (pkgs: {
        default = pkgs.mkShell.override { stdenv = pkgs.llvmPackages.libcxxStdenv; } {
          inputsFrom = [ self.packages.${pkgs.stdenv.hostPlatform.system}.filament-desktop ];
          FILAMENT_DIR = self.packages.${pkgs.stdenv.hostPlatform.system}.filament;
        };
      });

      nixosModules.default = import ./nix/module.nix self;

      nixosConfigurations = {
        iso-aarch64 = iso "aarch64-linux";
        iso-x86_64 = iso "x86_64-linux";
      };
    };
}
