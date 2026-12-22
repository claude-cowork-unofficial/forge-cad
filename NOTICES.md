# Third-party software in Forge CAD

Forge CAD bundles these libraries. Their own license texts ship inside their packages (see `node_modules/<package>/LICENSE` after `npm install`, and the Microsoft.Web.WebView2 NuGet package).

| Library | Used for | License |
| --- | --- | --- |
| OpenCascade Technology, via `replicad-opencascadejs` 1.2.1 | The CAD geometry kernel (B-rep modeling, STEP read/write) | LGPL 2.1 (OpenCascade's LGPL with its exception) |
| `replicad` 1.2.1 | JavaScript modeling API over OpenCascade | MIT |
| `three` 0.170.0 | 3D viewport, gizmo, convex hull | MIT |
| `esbuild` 0.24.0 | Build-time bundler (not shipped) | MIT |
| Microsoft.Web.WebView2 1.0.4314.35 | Windows window that hosts the app | Microsoft WebView2 SDK license (BSD-style) |

## About the LGPL library

The OpenCascade WebAssembly module is shipped unmodified, as the separate file `occ.wasm.gz` that the app unpacks to `%LOCALAPPDATA%\ForgeCAD\app\...\web\`. You can replace that file with your own build of `replicad-opencascadejs` (gzip-compressed `replicad_single.wasm`) built from its public source: https://github.com/sgenoud/replicad

## Native version

| Library | Used for | License |
| --- | --- | --- |
| OpenCascade Technology 7.9 | Geometry kernel and 3D view | LGPL 2.1 with the OpenCascade exception |
| Qt 6 | Windows, menus and drawing | LGPL 3 |
| Roboto, Roboto Mono, Bebas Neue, Pacifico | Fonts for the text tool | SIL Open Font License 1.1 (texts in `native/resources/fonts`) |

In the bundled fonts, overlapping outlines were merged and the screen hints removed.
