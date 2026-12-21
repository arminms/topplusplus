---
title: top++
subtitle: Multiplatform System Information and Monitoring Tool
description: Documentation for top++, a multiplatform system information and monitoring tool written in C++23.
---

[![GitHub Release](https://img.shields.io/github/v/release/arminms/topplusplus?logo=github&logoColor=lightgray)](https://github.com/arminms/topplusplus/releases)
[![GitHub License](https://img.shields.io/github/license/arminms/topplusplus?logo=github&logoColor=lightgrey&color=green)](https://github.com/arminms/topplusplus/blob/main/LICENSE)

---

::::{grid} 1 1 2 2

:::{grid-item}

A multiplatform system information and monitoring tool in `C++23`. Under the hood,
`top++` relies on two other awsome C++ libraries: [FTXUI](https://github.com/ArthurSonzogni/FTXUI) for the terminal user interface, and [lfreist-hwinfo](https://github.com/lfreist/hwinfo) for hardware detection.

:::

:::{grid-item}

```{image} ./images/animated_logo.gif
:label: animated-logo
```

<!-- ```{image} ./images/logo.svg
:label: logo
``` -->

:::

::::

---

(features)=
## Features 🥇
- 🖥️ Multiplatform (<wiki:Linux> | <wiki:macOS> | <wiki:Windows>)
- 🕹️ Out of the box support for GPUs (<wiki:AMD> | [Apple](wiki:Apple_Inc.) | <wiki:Intel> | <wiki:NVIDIA>)
- 📱 [Responsive](wiki:Responsive_web_design) [terminal](wiki:Terminal_emulator) interface
- 🎨 Theme-aware interface with light/dark autodetection mode in supporting terminals
- 📦 Single self-contained executable
- 🛠️ Easy one line installation command on all platforms