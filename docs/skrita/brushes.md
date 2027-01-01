# Starter brush inventory — ADI-6

`devtools/skrita-brushes/presets.json` is the versioned, machine-readable inventory for the eight roles in [interactions.md](interactions.md). It references existing shipped resources; it does not install resources or alter workspaces, presets, thumbnails or UI. Initial sizes are document pixels, applied on first setup only; graphite is the default at 8 px / 100% opacity. Later changes follow native per-preset state.

| Role | Exact stored resource name | Initial size |
| --- | --- | --- |
| Graphite pencil | `c)_Pencil-2` | 8 px |
| Hard ink pen | `d)_Ink-1_Precision` | 6 px |
| Pressure-sensitive ink pen | `d)_Ink-3_Gpen` | 10 px |
| Opaque round paint | `b)_Basic-5_Size` | 24 px |
| Soft airbrush | `b)_Airbrush_Soft` | 80 px |
| Smudge | `k)_Blender_Basic` | 32 px |
| Broad marker | `e)_Marker_Chisel_Smooth` | 32 px |
| Soft eraser | `a)_Eraser_Soft` | 40 px |

## Identity and fallback contract

All entries are in `krita/data/bundles/Krita_4_Default_Resources.bundle`, installed on desktop and Android by `krita/data/bundles/CMakeLists.txt`. That file also ships RGBA and SeExpr bundles and, on desktop, Krita 3 resources; no role depends on those additional bundles. Keep the complete original bundle available, rather than extracting only these eight KPPs.

Each record includes the `paintoppresets` resource type, exact filename, bundle member path, MD5 over the uncompressed KPP bytes (matching the bundle manifest and Krita resource signatures), and SHA-256 over those same bytes. The bundle itself is pinned with SHA-256. MD5 is a compatibility identity, not a security guarantee. Numeric resource database IDs are installation-specific and deliberately absent. The round-paint filename is `b)_Basic-5_Size_default.kpp`, but its embedded name is `b)_Basic-5_Size`; do not derive names from filenames.

Future consumers should resolve active installed presets by MD5 first, exact filename second, exact resource name last. Filename/name matches are compatibility fallbacks and do not establish byte identity; require matching resource type and intended engine, and preserve user replacements. For ambiguous fallback matches, prefer the pinned shipped storage if present; otherwise offer the resource picker rather than selecting an arbitrary duplicate. Never accept Krita's generic default-preset fallback as a successful role resolution. Missing, inactive or unsuitable resources leave that role unavailable with a picker replacement route; never silently download or substitute. `KisResourcesInterface.h` documents that `bestMatch` may return a fallback resource, whereas `exactMatch` can return null; integration must enforce this contract explicitly.

## Provenance and licence evidence

The local bundle's `meta.xml` identifies the resource set as the standard Krita 4 resources, created 16/03/2018 using Krita 4.1.0-pre-alpha (git 292cad9). Author/creator: “Deevad with derivations of the brushes of Ramon Miranda, Razvanc, Radian, Wolthera, Storm, Scottyp and other.” Website: `http://krita.org`; contact: `foundation@krita.org`. Its user-defined `license` value is exactly `CC-0`. These are bundle metadata claims, recorded without inventing individual brush authorship or a different SPDX declaration.

Preserve this metadata and the upstream notices when redistributing the bundle. `krita/data/README` separately says shipped GBR/GIH/VBR brushes and GPL palettes originate in David Revoy's Chaos and Evolutions set and Ramon Miranda's Gimp Paint Studio, distributed under Creative Commons Attribution 3.0. It attributes David REVOY and Blender Foundation and includes exceptions; retain the full original README rather than replacing it with this summary. That notice concerns those resource types, while the bundle metadata declares CC-0 for the bundle. This inventory does not resolve the broader scope overlap or claim that every ancillary resource has independently established CC0 provenance. The bundle README only describes the directory purpose. No proprietary SketchBook formulas, icons or external downloads are used.

The precision ink and marker KPPs declare `abominable_snowman.png` in `requiredBrushFilesList`; it exists in the same bundle and is hashed in the inventory. Their active `brush_definition` uses an automatic tip, so the declaration may be historical; retain the dependency rather than discarding it. All eight active brush definitions use automatic tips. Other pattern/masking and indirect resource dependencies have not been exhaustively audited; keeping the whole shipped bundle and upstream notices is the boundary for this starter inventory.

## Verification and remaining gaps

Run from the checkout root:

```sh
python3 devtools/skrita-brushes/verify.py
```

The standard-library verifier checks the bundle hash, eight-role order and prescribed sizes, every KPP's MD5 and SHA-256, manifest MD5, embedded resource name and engine, selected behavioural XML parameters, and declared dependency bytes. A changed bundle fails verification; review and deliberately update the inventory rather than regenerating hashes blindly. It reads only local bundle contents and does not need Krita, a build, or network access.

Static evidence confirms the smudge engine is `colorsmudge`; the soft eraser uses `CompositeOp=erase` even though `EraserMode=false`. Airbrush has pressure-opacity enabled and pressure-size disabled. Both ink candidates have pressure-size enabled: “hard ink” describes the intended crisp drawing role, not a promise of constant width. The marker's automatic tip is circular despite its chisel name; broad-marker feel is provisional. Graphite appearance, opacity/flow response, smudge colour pickup, edge softness and marker feel require real pen strokes in Krita at the proposed sizes. Static XML and names do not establish SketchBook equivalence.

Not completed here: installed-resource lookup, availability under user-disabled bundles, duplicate-name resolution in a running application, resource-picker UI, workspace integration, tablet/pressure testing, rendered-stroke comparisons, exhaustive dependency licensing, and user brush-feel sign-off. This inventory is ready for integration review, not runtime acceptance.
