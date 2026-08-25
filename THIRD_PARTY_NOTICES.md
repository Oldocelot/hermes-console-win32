# Third-Party Notices

Hermes Console includes the following third-party software. These notices apply
to the listed components; the Hermes Console project itself is licensed under
the MIT License in [`LICENSE`](LICENSE).

## Clay 0.14

- **Project:** Clay
- **Copyright:** Copyright (c) 2024 Nic Barker
- **Source:** https://github.com/nicbarker/clay
- **Local files:** `vendor/clay.h`, `vendor/clay_renderer_gdi.c`
- **License:** zlib/libpng; the complete notice is preserved in
  [`vendor/CLAY-LICENSE.md`](vendor/CLAY-LICENSE.md).
- **Local modifications:** The vendored GDI renderer is altered for UTF-8 text,
  balanced device-context cleanup, and a post-render hook. Deliberate changes
  are marked `[hermes]` in the source. `vendor/clay.h` is unmodified.

The Clay acknowledgment is included here for clarity even though the
zlib/libpng license does not require acknowledgment in product documentation.
