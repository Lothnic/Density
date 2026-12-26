# Where this renderer comes from

`engine/native` was written to give the same bytes as the renderer shipped in Density v0.1.1. That renderer is the machine code of
`libfilm.so`, a library from another developer's Android app, translated for the PC. The library, the translator and the tests that
compare single stages are not kept here. Addresses in comments ("Reference: 0x...") point into that library.
**No permission from its authors is recorded here. Settle that, or replace the parts read out of the library, before this renderer or v0.1.1 is given to anyone outside.**

| Part | Origin |
|---|---|
| `film_data.cpp` | Rings, coatings, base, gamma, correction and match tables of the three films, **read out of the library** and written as decimals |
| `response_data.cpp` | The proof's response tables, **read out of the library** |
| Constants in `raw.cpp`, `transport.cpp`, `positive.cpp`, `crystals_cpu.cpp`, `shaders/` | Found by reading the library's instructions and by measuring its results |
| C++ source | Written for Density, by people and programs that had read the library's instructions. Not a clean-room work |
| `statistics.cpp`, `shaders/statistics.comp`, `pace.cpp` | Written for Density, not in the library. The formulas are textbook ones and the hash is pcg4d (Jarzynski and Olano, 2020). The numbers they work on are the coatings of `film_data.cpp`, so the grain is still that film's |
| `shaders/` | Written for Density, but a **close rewrite**: same steps, nearly the same buffer layout and the same order of arithmetic, which equal bytes require. No text or comments were copied |
| `developed.*`, `shaders/crystals_fast.*` | Written for Density from the theory of thinned Poisson processes. They use the coatings of `film_data.cpp` and follow the distributions of the exact crystals. The hash is PCG4D (Jarzynski and Olano, 2020) |
| Demosaicing in `raw.cpp` | The published AHD algorithm (Hirakawa and Parks), in the arithmetic order of LibRaw |
| LibRaw, Vulkan loader, zlib | Libraries of the system, linked and not included |

The names Neon, Helium and Silver are Density's own.
Being separate source makes it editable. It does not by itself settle whose film data and design this is.
