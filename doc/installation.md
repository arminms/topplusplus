---
title: Installation
subject: Installing top++ on your system
subtitle: Binaries and from source
short_title: Installation
description: top++ is available through GitHub.
---

## Precompiled binaries
Run one of the following commands depending on your platform. You can use the same commands to update to the latest version if you've already installed it. Once done, you can run it by entering `top++`.

### Linux/WSL
On x86_64 Linux, you can install it in a local folder in your path by running the following command:
```sh
curl -sSL https://github.com/arminms/topplusplus/releases/latest/download/top++-linux-x86_64.tar.gz | tar -xz -C ~/.local
```
For [ARM](wiki:ARM_architecture_family) Linux, replace `x86_64` in the above URL with `aarch64` or use [Homebrew](https://brew.sh/) as described [below](#homebrew).

### macOS
On macOS, there is no local folder in the path by default. So, the following command requires superuser unless you install it in a local folder in your path by changing the `/usr/local` at the end:
```sh
sudo curl -sSL https://github.com/arminms/topplusplus/releases/latest/download/top++-macos-universal.tar.gz | tar -xz -C /usr/local
```
Alternatively, you can use [Homebrew](https://brew.sh/) as described [below](#homebrew).

### Windows
You have to use `Command Prompt` for this. It doesn't work in `Windows PowerShell` (YOU HAVE BEEN WARNED).

```sh
curl -sSL https://github.com/arminms/topplusplus/releases/latest/download/top++-windows-x86_64.tar.gz | tar --strip-components=1 -xz -C %USERPROFILE%\AppData\Local\Microsoft\WindowsApps
```

(homebrew)=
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
