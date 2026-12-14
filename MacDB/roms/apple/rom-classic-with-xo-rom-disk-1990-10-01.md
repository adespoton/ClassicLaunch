# Classic with XO ROM Disk

ROM firmware entry — metadata only. No binary image is stored here.

## Identification
| Field | Value |
|-------|-------|
| Source machine | Classic with XO ROM Disk |
| Date | 1990-10-01 |
| ROM header checksum | A49F9914 |
| MD5 | c229bb677cb41b84b780c9e38a09173e |
| ROM size | 512K |
| Codename | XO |

## Technical
| Field | Value |
|-------|-------|
| CPU | MC68000 |
| Supported memory | 1-4M |
| Supported screen | 512x342x2 |
| Supported OS | 6.0.7-7.5.5 |

## Notes
The last 256k of the Macintosh Classic ROM is not included in the "ROM Checksum".   The "ROM md5 Checksum" is upon the entire 512k. It has the ability to boot from ROM by holding down cmd+opt+x+o at startup.  Limited support in Basilisk II.

## Sources
- [mac_emulation_matrix](../../sources/mac_emulation_matrix.md)
- [MacROMan test image: 1990-10-01 - A49F9914 - Classic with XO ROM Disk - 6.0.7-7.5.5 - 1-4M.rom](https://github.com/joevt/MacROMan/tree/master/TestImages)

