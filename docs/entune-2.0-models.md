# Entune 2.0 model IDs (DRA74x / Jacinto 6)

This page lists the Toyota Entune 2.0 Panasonic 13.5CY software/model ID
family based on the TI DRA74x (Jacinto 6) platform.

**OpenEntune testing boundary:** the v0.1.0 release and the target details in
[entune-2.0.md](entune-2.0.md) are verified only on **`13TDANNA-DA11`**
(Toyota `86100-35412`, CQ-XT15EAAJ).  The other model IDs below belong to the
same Entune 2.0 / DRA74x software family, but have not been hardware-tested
with OpenEntune.  Back up the unit and use the USB-only menu first on any
untested model.

The model ID is the prefix such as `13TDDANA-DA11`; the suffix after the
underscore in a `.kwi` filename (`_0127`) is the firmware release number.

## Toyota Entune 2.0 — confirmed US/Mexico DRA74x family

| Head unit | Software/model ID | Model years / vehicles | Known recent KWI example |
| :--- | :--- | :--- | :--- |
| Entune Audio | **`13TBDANA-DA10`** | 2016–2018 Prius, Prius V, Tacoma, Tundra | `13TBDANA-DA10_0084.kwi` |
| Entune Audio | **`13TBDANA-DA11`** | 2018–2019 Yaris | `13TBDANA-DA11_0081.kwi` |
| Entune Audio | **`13TBDANA-DA20`** | 2019–2020 Prius, Prius Prime | `13TBDANA-DA20_0083.kwi` |
| Entune Audio Plus | **`13TDDANA-DA10`** | 2016–2018 Sequoia, Tacoma, Tundra | `13TDDANA-DA10_0127.kwi` |
| Entune Audio Plus | **`13TDDANA-DA11`** | 2016–2018 Avalon, Avalon HV | `13TDDANA-DA11_0127.kwi` |
| Entune Audio Plus | **`13TDDANA-DA12`** | Tundra (South America) | `13TDDANA-DA12_0097.kwi` |
| Entune Audio Plus | **`13TDDANA-DA13`** | 2018–2019 Yaris | `13TDDANA-DA13_0126.kwi` |
| Entune Audio Plus | **`13TDDANA-DA20`** | 2019 Sequoia, Tacoma, Tundra | `13TDDANA-DA20_0125.kwi` |
| Entune Premium Audio | **`13TDANNA-DA11`** | 2016–2018 4Runner, Highlander, Highlander HV, Sequoia, Sienna (2016–2017), Prius, Prius Prime, Prius V, Tacoma, Tundra | `13TDANNA-DA11_0167.kwi` |
| Entune Premium Audio | **`13TDANNA-DA12`** | 2016–2018 Avalon, Avalon HV | `13TDANNA-DA12_0167.kwi` |
| Entune Premium Audio | **`13TDANNA-DA21`** | 2019–2020 4Runner, Highlander, Highlander HV, Sequoia, Prius, Prius Prime, Tacoma, Tundra | `13TDANNA-DA21_0166.kwi` |

`13TDDANA-DA12` is the Tundra (South America) variant documented in
T-SB-0103-16 Rev1; the other entries are from T-SB-0045-22 Rev1 (US/Mexico).
The KWI examples are the latest files listed in those public bulletins, not a
guarantee that no later release exists.

The DRA74x / Jacinto 6 platform for `13TDANNA-DA11` and `13TDANNA-DA21` has
also been confirmed from firmware inspection (`jacinto6`, `dra74x`,
`J6_Master`, `devu-omap5-xhci.so`).

## Regional 13T-family model IDs

| Software/model ID | Notes |
| :--- | :--- |
| **`13TDANME-DA03`** | Middle East/GCC 2016–2017 Prius Premium Audio, observed on real units.  Same `13TDAN` family, but no public Toyota TSB firmware list; confirm hardware from a unit dump. |
| **`13TDANME-...`** | Middle East Premium Audio family stem, seen in 13.5CY firmware tables |
| **`13TFDAEU-...`** | Europe Toyota Touch family stem, seen in 13.5CY firmware tables |
| **`13TDANZA-...`** | South Africa/regional family stem, seen in 13.5CY firmware tables |
| **`13TSDACN-...`** | China/regional family stem, seen in 13.5CY firmware tables |

Those regional stems appear in 13.5CY firmware display/model tables as
`-DA00` defaults; they are not proof of every actual regional release ID.
Public Toyota TSBs do not enumerate all worldwide regional firmware files.

## Do not include: older 13CY / Jacinto 5 family

The following are frequently confused with the DRA74x list but are the older
13CY / TI Jacinto 5 platform, not Entune 2.0 DRA74x:

- `13TBDANA-DA00`, `13TBDANA-DA01`
- `13TDDANA-DA00`, `13TDDANA-DA02`
- `13TDANNA-DA00`, `13TDANNA-DA01`, `13TDANNA-DA02`

Examples: `13TDANNA-DA00_0215.kwi`, `13TDDANA-DA00_0157.kwi`,
`13TDANNA-DA02_0089.kwi`.

## Lexus Enform 2.0 note

Lexus Enform 2.0 model IDs are not part of the 13T / DRA74x family
listed above:

- `13LHENNA-*`, `13LWENNA-*`, `13LHEANA-*` are older Denso/Linux i586
  navigation systems, not Panasonic DRA74x.
- `17LDL2NA-DBxx` / `17LML2NA-DBxx` are Panasonic Enform 2.0 DCU/MEU systems
  (`17L` / `17CY+` family), with regional variants such as `17LDL2EU`,
  `17LML2ME`, and `17LDL2KR`.  They are a separate platform and are not
  confirmed as DRA74x / Jacinto 6.

## Sources

- Toyota **T-SB-0045-22 Rev1** (April 29, 2022), *Entune Audio Head Unit
  Software Update (Panasonic)*:
  <https://static.nhtsa.gov/odi/tsbs/2022/MC-10220177-9999.pdf>
- Toyota **T-SB-0103-16 Rev1** (October 14, 2016), *Entune Audio Head Unit
  Software Update (Panasonic)*:
  <https://static.nhtsa.gov/odi/tsbs/2016/MC-10132860-9999.pdf>
- Toyota **T-SB-0035-16** and **T-SB-0160-14** for the older 13CY / Jacinto 5
  family.
- Lexus **L-SB-0028-19**, **L-SB-0022-19**, and **L-SB-0007-23** for the
  separate Enform 2.0 `17L` DCU/MEU family.
