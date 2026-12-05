name: Build 3DSX

on:
  push:
    branches: [ main, master ]
  pull_request:
    branches: [ main, master ]
  workflow_dispatch:

jobs:
  build:
    runs-on: ubuntu-latest
    container:
      image: devkitpro/devkitarm:latest

    steps:
      - name: Checkout repository
        uses: actions/checkout@v4

      # Optional: Uncomment the block below if your project needs extra libraries (like citro2d, zlib, etc.)
      # - name: Install additional 3DS libraries
      #   run: dkp-pacman -Syu --noconfirm 3ds-zlib 3ds-libpng

      - name: Build 3DSX
        run: make

      - name: Upload 3DSX artifact
        uses: actions/upload-artifact@v4
        with:
          name: 3ds-homebrew-build
          path: |
            *.3dsx
            *.smdh
