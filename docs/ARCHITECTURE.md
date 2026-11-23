# Architecture

![ln architecture](ln_arch.drawio.svg)

## Principles

- [SOLID](https://en.wikipedia.org/wiki/SOLID) principles with a touch of
  pragmatism.
- Big attention to architecture leveraging portability, modularity, simplicity,
  performance, maintainability, and reusability.
- Composition over inheritance is generally preferred.
- C++ preferred over C wherever possible.
- `ln` requires C++23, and C23. Their features can be used anywhere in the
  codebase and do not count as dependencies.

## Core

`core` is a special module located under [`ln/core`](../ln/core/). It
incorporates essential utilities, interfaces and contracts tailored for embedded
RTOS - provides a platform-agnostic abstraction layer which makes it possible to
build modular, portable, and testable embedded applications. It is an
abstraction layer between different platforms (ports) and modules as well as
applications. `core` is entirely platform-independent, and platform-specific
code is decoupled through the [port system](#port-system).

### Logging

  Logging is considered an essential part of `ln`, therefore `core` defines a
  logging interface in [`ln/log.h`](../ln/core/include/ln/log.h) - `LN_LOG_*`
  preprocessor macros. `ln` also features a [`logger`](../ln/logger/) module
  (implementation) made to integrate with the logging interface. If the `logger`
  module is included into the build, the logging macros in `core` expand to
  nothing. In theory, the logging interface could relatively easily adapt to
  third-party logging solutions as well.

## Modules

- Modules are distinct features organized under the [`ln/`](../ln/) directory.
- Contents of `core` take place directly in the `ln::` namespace, while every
  other module resides in its respective `ln::<module_name>::` namespace.
- By design, modules rely on [`core`](#core) for essential utilities,
  interfaces, and contracts and shall stay decoupled from platform as much as
  possible. Understandably, some modules may be inherently platform-specific and
  require special handling (e.g. `ln::prof`).
- Optional features that bring in additional dependencies (to other modules or
  3rd-party libraries) should never introduce mandatory dependencies to maintain
  modularity. This can be achieved through well-defined interfaces, simple
  preprocessor directives, dependency injection through a class's `Cfg` (see
  [Configuration](CODING_STYLE.md#configuration)). The interfaces may live in
  `core` if they appear fundamental and are widely applicable across multiple
  modules (e.g., `ln::File`). See [Interfaces](#interfaces).

## Port System

Ports are CMake libraries that adapt platform to the `core` abstractions. A
project build that uses `ln` can select and use only one port in a build at a
time. Ports carry different platform-specific dependencies and may cover some
part or all of the `core` requirements. For example,
[`port/FreeRTOS`](../port/FreeRTOS) only covers the RTOS-related abstractions
and does not provide a complete implementation for all `core` requirements.
However, it is used as a building block for a complete port like
[`port/STM32F3_FreeRTOS`](../port/STM32F3_FreeRTOS).

Some core abstractions are C++ classes. `core` defines shared base classes under
the `ln::port_base` namespace, which are then extended by the ports to provide
platform-specific implementations. `ln::port_base` is the contract between
`core` and the ports and is not meant at higher abstraction levels.
