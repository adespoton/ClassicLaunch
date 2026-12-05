# MacDB

A collective knowledge base of Apple hardware, software, ROMs, and the emulators and systems that allow it all to run.

## Purpose

MacDB collects, cross-references, and preserves information about:

- **Apple hardware** — computers, peripherals, and prototypes (Apple II, Macintosh, Lisa, Newton, iPod, and more)
- **Apple software** — operating systems, applications, and utilities
- **ROMs** — firmware dumps, catalogued as metadata (identifying information only; no binaries are distributed here)
- **Emulators & systems** — software and hardware that runs Apple software (emulators, FPGA recreations, accelerator cards, etc.)

## Repository structure

```
hardware/     Apple hardware, organized by family
software/     Apple operating systems and applications
roms/         ROM metadata and catalog (no binaries)
emulators/    Emulators and systems that run Apple software
sources/      Incorporated sources with citations
data/         Structured data (JSON/CSV/YAML) powering the catalogs
docs/         Methodology, contribution guide, source-citation conventions
```

## Contributing

We welcome sources in any reasonable format — dump them in and we'll integrate them. See `docs/CONTRIBUTING.md` (coming soon) for citation conventions.

Open an issue or pull request to add or correct information.

## Legal notice

This project documents Apple hardware, software, and ROMs. It does **not** host or distribute copyrighted ROM binaries, system software, or applications. ROM entries contain identifying metadata only (part numbers, versions, sizes, checksums where available).

## License

MIT License. See [LICENSE](LICENSE).