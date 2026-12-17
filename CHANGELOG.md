# Changelog

## 0.0.2

- Updated: The client is generated from the kernel's core contract `share/api/exponential-core.openapi.json`
  (schema `32822b8b68a6`, published by se7enxweb/exponential since `d867300022`, before `da5fb4df49c5`), the read API with the editorial, media and access feature sets. The scripts take
  `CONTRACT=core|extended` (default core).
- Added: The operations of the editorial, media and access feature sets: drafts, versions, diff, locks, locations,
  translations, approval, scheduling, preview tokens, uploads, image aliases and focal points, access checks.
- Updated: `GET /resolve` takes `urlAlias`; `path` is deprecated and still accepted.
- Updated: `Content` is one object schema instead of an `allOf`, every cacheable GET takes `If-None-Match`, and eztags
  fields carry `<field>_tags`.
- Updated: `exp_resolve_path` takes `url_alias` before the deprecated `path`; `expcat resolve` passes the address as
  both, so it reads the same content from kernels before the 6.0.15 contract and current ones.

## 0.0.1

- Added: The Amiga client of the content REST API `/api/content/v1`: a C89 library for AmigaOS 3.x (68020+) over
  `bsdsocket.library` and AmiSSL, whose value types and operations (`exp_api.h`, `exp_api.c`) are generated from the
  kernel's core contract (OpenAPI 3.1, schema da5fb4df49c5) by `scripts/generate.py`; a small JSON parser, an
  HTTP/1.1 client and transports for Amiga systems and POSIX hosts are written by hand.
- Added: `expcat`, a Shell example (version, content, location, children, search, resolve), and `ExpReader`, an
  Intuition reader that lists a location's children and shows an item's title and text.
- Added: CI cross-compiles for AmigaOS 3.x (bebbo's m68k-amigaos-gcc), AmigaOS 4.x and MorphOS in the AmigaDev
  toolchain containers (the Makefile's AROS x86_64 target is not checked yet), checks the portable core as strict C89, reads fixtures of the contract with the
  parser and the decoders, and checks that the generated C layer is current; the Contract workflow regenerates it
  from the kernel's current contract. A release carries an LHA archive per target.
