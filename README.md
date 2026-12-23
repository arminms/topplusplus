# ![top++](doc/images/logo.svg)

[![GitHub Release](https://img.shields.io/github/v/release/arminms/topplusplus?logo=github&logoColor=lightgray)](https://github.com/arminms/topplusplus/releases)
[![GitHub License](https://img.shields.io/github/license/arminms/topplusplus?logo=github&logoColor=lightgrey&color=green)](https://github.com/arminms/topplusplus/blob/main/LICENSE)
[![Build and Test (Linux/macOS/Windows)](https://github.com/arminms/topplusplus/actions/workflows/cmke-multiplatform.yml/badge.svg)](https://github.com/arminms/topplusplus/actions/workflows/cmke-multiplatform.yml)
[![view documentation](https://img.shields.io/badge/view-documentation-yellow?style=flat&logo=github&logoColor=lightgray)](https://armin.sobhani.me/topplusplus/)
[![GitHub issues](https://img.shields.io/github/issues/arminms/topplusplus?logo=github&logoColor=lightgray&color=orange)](https://github.com/arminms/topplusplus/issues)

## Index
- [Description](#description)
- [Features](#features)
- [Installation](#installation)
  - [Linux/WSL](#linuxwsl)
  - [macOS](#macos)
  - [Windows](#windows)
  - [Homebrew (macOS, Linux and WSL)](#homebrew-macos-linux-and-wsl)
- [Building from source](#building-from-source)
  - [Requirements](#requirements)

## Description

Multiplatform system information and monitoring tool in `C++23`. Under the hood,
`top++` relies on two other awsome C++ libraries: [FTXUI](https://github.com/ArthurSonzogni/FTXUI) for the terminal user interface, and [lfreist-hwinfo](https://github.com/lfreist/hwinfo) for hardware detection.

## Features
* 🖥️ Multiplatform (Linux/macOS/Windows)
* 🕹️ Out of the box support for GPUs (AMD/Apple/Intel/NVIDIA)
* 🧠 Out of the box support for NPUs (Intel)
* 📱 Responsive interface
* 🎨 Theme-aware interface with light/dark autodetection mode in supporting terminals
* 📦 Single self-contained executable
* 🛠️ Easy one line installation command on all platforms

## Installation
Run one of the following commands depending on your platform. You can use the same commands to update to the latest version if you've already installed it. Once done, you can run it by entering `top++`.

### Linux/WSL
On x86_64 Linux, you can install it in a local folder in your path by running the following command:
```sh
curl -sSL https://github.com/arminms/topplusplus/releases/latest/download/top++-linux-x86_64.tar.gz | tar -xz -C ~/.local
```
For ARM Linux, replace `x86_64` in the above URL with `aarch64` or use [Homebrew](https://brew.sh/) as described [below](#homebrew-macos-linux-and-wsl).

### macOS
On macOS, there is no local folder in the path by default. So, the following command requires superuser unless you install it in a local folder in your path by changing the `/usr/local` at the end:
```sh
sudo curl -sSL https://github.com/arminms/topplusplus/releases/latest/download/top++-macos-universal.tar.gz | tar -xz -C /usr/local
```
Alternatively, you can use [Homebrew](https://brew.sh/) as described [below](#homebrew-macos-linux-and-wsl).

### Windows
You have to use `Command Prompt` for this. It doesn't work in `Windows PowerShell` (YOU HAVE BEEN WARNED).

```sh
curl -sSL https://github.com/arminms/topplusplus/releases/latest/download/top++-windows-x86_64.tar.gz | tar --strip-components=1 -xz -C %USERPROFILE%\AppData\Local\Microsoft\WindowsApps
```

### Homebrew (macOS, Linux and WSL)
If you already have installed [Homebrew](https://brew.sh/), the recommended way to install `top++` is the following commnad:
```
brew install arminms/tap/topplusplus
```

## Building from source
### Requirements
* CMake 3.25.2+
* C++23 compiler
  - GCC 14+
  - Clang 20+ (libstdc++ 14+ or libc++ 20+)
  - Apple Clang 16+ (Xcode 16)
  - MSVC 19.40+ (Visual Studio 2022 17.10)
  - MinGW-w64 with GCC 14+

Once you have your CMake and compiler in order, run the following commands in a terminal:
```sh
git clone https://github.com/arminms/topplusplus.git
cd topplusplus
cmake -S . -B build
cmake --build build --config Release --parallel
cmake --install build
```
