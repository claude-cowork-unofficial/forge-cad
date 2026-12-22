# Forge CAD Native

Native rewrite of Forge CAD in C++17 with Qt 6 Widgets and OpenCascade (OCCT) for both
geometry and 3D display. There is no web engine. Project files use the same `.forgecad`
JSON format as the web/WebView2 version, so designs move between the two.

## Layout

- `src/Expr.*`      expression evaluator (port of src/expr.js): units, params, functions
- `src/Mat.h`       column-major 4x4 helpers (port of src/mat.js), gp_Trsf conversion
- `src/Kernel.*`    feature evaluation with prefix cache (port of src/kernel.js)
- `src/Doc.*`       App state: document JSON, undo/redo, selection, autosave, kernel thread
- `src/Viewer.*`    QOpenGLWidget + OCCT V3d/AIS: plate, view cube, bodies, picking, gizmo
- `src/MainWindow.*` ribbon, browser, timeline, property panel, status bar, file actions
- `src/Settings.*`  settings store (QSettings) + settings dialog
- `src/Theme.*`     dark/light Qt style sheets, SVG icons

## Builds

`.github/workflows/native.yml` builds on GitHub Actions with conda-forge OCCT + Qt:
Windows x64, macOS arm64, macOS x64, Linux x64 and Linux arm64 (Raspberry Pi 5).
Each job runs `ForgeCAD --selftest` (builds a model, exports STEP, saves a screenshot)
and publishes zips/AppImages to the `native-latest` release.

## Roadmap (percent of full parity with the web version + new tools)

| # | Part | Weight | Status |
|---|------|--------|--------|
| 1 | Build system, CI for 5 targets, packaging, self-test | 5 | done |
| 2 | Viewer: OCCT in Qt, plate/grid, view cube, orbit/pan/zoom presets | 6 | done |
| 3 | Document, .forgecad compat, undo/redo, autosave, parameters | 6 | done |
| 4 | Kernel core: shapes, booleans, group/holes, move/copy/scale/mirror/pattern/combine/import | 8 | done |
| 5 | Main window: ribbon, browser, timeline, property panel, status bar, themes | 8 | done |
| 6 | Placement, selection, gizmo move/rotate, resize handles, trash, nudge | 7 | done |
| 7 | STEP import/export with names, colors, manifold checks | 3 | done |
| 8 | Sketcher | 10 | done |
| 9 | Extrude, revolve, fillet, chamfer, shell, draft, hull with picking + drag arrows | 8 | done |
| 10 | Text/engrave, loft, sweep, holes, threads | 8 | done |
| 11 | Print prep: lay flat, overhang view, bed, STL/3MF | 4 | done |
| 12 | Settings dialog: units, grid, mouse/keys, look, defaults | 5 | done |
| 13 | Measure, section, align | 3 | done |
| 14 | Stress test (FEA port) | 8 | done |
| 15 | Wind tunnel (LBM port) | 8 | done |
| 16 | Polish and tests | 3 | in progress |

Quarter mark = parts 1-4 done plus a usable main window (part 5) and STEP export (part 7).

## Where things live

- `Kernel`, `Solids`, `Sketch2D`: all geometry. `Solids` builds text, loft, sweep, holes, threads and hull. Threads are cut in short pieces and checked against the exact volume.
- `Mesh`: triangles for STL, 3MF, stress and pressure colors. Exports are retried with other settings until the mesh is watertight and manifold.
- `Fea`, `Aero`, `Par.h`: the two solvers and their thread pool.
- `Viewer`: the 3D view. `Overlay`: drag handles, size tags and legends on top of it. `SceneObjs`: colored meshes and line bundles.
- `Sketcher`: drawing mode. `ToolsSketch`, `ToolsParts`, `ToolsInspect`, `ToolsSim`: the tools, as members of `MainWindow`.

A tool opens a dialog with a live preview (`featureDialog`) or its own panel (`beginTool`). Both clean up through `clearToolScene`.
