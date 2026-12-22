# Bundled UI fonts

WindowsMonitor embeds small static subsets of the UI fonts used by the D2
design. They are linked into the executable as RCDATA resources 201–204 and
extracted to `%LOCALAPPDATA%\WindowsMonitor\fonts` the first time a UI needs
them. If the resources are unavailable, the UI falls back to `Segoe UI` and
`Microsoft YaHei UI`.

| File | Source | Weight | Size |
|---|---|---:|---:|
| `Inter-Regular.ttf` | Inter v4.1, `InterVariable.ttf` (opsz 14, wght 400) | 400 | 96,632 B |
| `Inter-Bold.ttf` | Inter v4.1, `InterVariable.ttf` (opsz 14, wght 700) | 700 | 97,000 B |
| `NotoSansSC-Regular.ttf` | Noto Sans SC v2.004 (`NotoSansSC[wght].ttf`, wght 400) | 400 | 398,256 B |
| `NotoSansSC-Bold.ttf` | Noto Sans SC v2.004 (`NotoSansSC[wght].ttf`, wght 700) | 700 | 399,016 B |

Total embedded font data: **990,904 bytes (about 0.94 MiB)**.

## Glyph coverage

- `glyphs.txt`: the Noto subset input — 1,166 CJK characters plus ASCII. The
  1,166 characters are the previous 1,162-character list plus four characters
  missing from the original UI subset: 拟、跃、删、距 (including 跃 and 拟 for
  the interface metric row and 虚拟网卡).
- `extra-frequency-1000.txt`: the 1,000 additional characters in frequency
  order. They come from Jun Da's *Modern Chinese Character Frequency List*
  (2004, via <https://github.com/thyrlian/namedict>), taking the highest-ranked
  characters not already present in the UI source. Because the source set
  overlaps the frequency list, this reaches rank 1,143 of the original list.
  The list is used only to choose characters; the font file itself is Noto
  Sans SC.
- The font subsets also retain ASCII (U+0020–007E), Latin-1/Extended-A,
  general/CJK punctuation and common symbol blocks. Every CJK character
  currently used in `src/ui`, `src/app` and `src/core` is covered by the
  bundled Noto family.

Inter is used for the brand title, large percentages, temperature, network
rates and other numeric fields; Noto Sans SC is used for Chinese and ordinary
body text. The subset files are static instances because the UI renderer is
GDI+; a variable font is not needed at runtime.

## How the subsets were made

The upstream variable fonts are not checked in. Use FontTools 4.69.1:

1. Instantiate the Inter variable font at `opsz=14` with `wght=400` and `700`
   (`fontTools.varLib.instancer`, `--update-name-table --no-recalc-timestamp`).
2. Instantiate `NotoSansSC[wght].ttf` at `wght=400` and `700` the same way.
3. Subset the Inter instances to the Latin/symbol ranges listed above; subset
   the Noto instances with `--text-file=glyphs.txt` plus those ranges.
4. Normalize Inter's name table to family `Inter`, subfamily `Regular`/`Bold`,
   `OS/2.usWeightClass` 400/700, and `fsSelection` regular/bold bits. GDI+
   exposes the optical-size instance as family name `Inter Text`; the runtime
   loader uses that name.

Upstream versions: Inter **4.001** (`InterVariable.ttf`, v4.1 release) and
Noto Sans SC **2.004-H2**. Sources:

- <https://github.com/rsms/inter/releases/tag/v4.1>
- <https://github.com/google/fonts/tree/main/ofl/notosanssc>
- <https://github.com/notofonts/noto-cjk>

Both families are licensed under the SIL Open Font License 1.1. The original
license texts are kept as `OFL-Inter.txt` and `OFL-NotoSansSC.txt`; keep them
with any redistributed font files.
