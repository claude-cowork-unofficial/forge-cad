# Forge CAD

A Windows CAD app that mixes **Tinkercad's** drag-and-drop shapes with **Fusion 360's** sketches, features and history timeline. It exports **real STEP files** (exact planes, cylinders, cones, spheres and tori from the OpenCascade kernel, not triangle meshes), and it can **stress test** parts and run them through a **wind tunnel**.

## Run it

### [Download ForgeCAD.exe](https://github.com/claude-cowork-unofficial/forge-cad/raw/main/ForgeCAD.exe)

1. Double-click `ForgeCAD.exe`. It is one file, with nothing to unzip or install.
2. If Windows shows "Windows protected your PC", click **More info**, then **Run anyway**. (The app is not code-signed.)
3. The first start unpacks the program into `%LOCALAPPDATA%\ForgeCAD\native`, which takes a few seconds.

Needs 64-bit Windows 10 or 11. This is the native version described at the end of this page. `single-exe/build.sh` makes the file. The older browser-engine version is still in `release/`.

## What it does

**Tinkercad side**
- Shapes: box (with rounded edges), cylinder, sphere, half sphere, cone, torus, tube, wedge, pyramid, polygon prism
- Solid / Hole on any body; **Group** merges solids and cuts holes
- Drag shapes from the ribbon or the Shapes panel straight onto the plate or onto a part (or click, then click where it goes)
- Drag parts to move them; drop them on the red bin to delete
- Handles on the selected part: white corner/side knobs resize, the top knob sets height, the black cone lifts, the blue ring turns it (15 degree steps, hold Shift for 1 degree); sizes show next to the mouse
- Snap grid
- Align, Drop to plate, Duplicate, arrow-key nudging

**Fusion 360 side**
- **Sketch** on the Top / Front / Right planes or on any flat face: line, rectangle, center rectangle, circle, 3-point arc, polygon, slot, construction lines; type exact sizes while drawing; with Select (Esc), drag the orange dots to reshape curves or drag a curve to move it
- Drag the blue arrow in the view to set Extrude distance, Fillet / Chamfer size, Shell wall and Pattern spacing
- **Extrude** (one side, both sides equal, two sides) and **Revolve**, as a new body or to join, cut or intersect
- **Fillet**, **Chamfer**, **Shell**, **Scale**, **Mirror**, **Pattern** (rows, grids, circular), **Combine** (join / cut / intersect), **Hull**
- **History timeline**: edit any step, rename, turn off, delete, or roll back; later steps rebuild
- **Parameters**: name numbers (for example `wall = 2`) and type names or math (`wall*2 + 1`) in any size box
- Move / rotate gizmo, view cube, orthographic view, section view, measure tool, undo / redo

**Simulation**
- **Stress test**: click any face and choose Hold still, Push, Pull or Press down from the menu; drag the round knob on a load arrow to set the force; pick the material; the part is colored **green (strong) to red (weakest)**, with peak stress, safety factor, bending and weight. Linear-static finite elements on a voxel mesh with bending-accurate brick elements (a 100 x 10 x 10 mm cantilever matches beam theory to within 0.1 percent on deflection).
- **Wind tunnel**: GPU lattice-Boltzmann air flow (D3Q19 with a turbulence model) around your part, with the build plate acting as the ground for parts sitting on it; live flow lines, pressure colors on the part (red pushing, blue suction), speed slice, and drag / lift / side forces with Cd and Cl. Good for comparing shapes; treat the numbers as estimates (roughly 20 to 30 percent).

**Files**
- **Export STEP**: selected bodies, or all visible solids. Each body becomes one closed solid with its color. The export checks for non-manifold or open edges and warns you.
- **Import STEP** files as bodies you can keep modeling on
- **Save / Open** projects as `.forgecad` files (full history, parameters and imported STEP data)
- **Auto-save**: your last design comes back when you reopen the app

## Mouse and keys

| Action | How |
| --- | --- |
| Orbit | Left-drag on empty space |
| Pan | Right-drag or middle-drag |
| Zoom | Mouse wheel (zooms toward the cursor) |
| Select / add to selection | Click / Shift+click |
| Move gizmo / rotate gizmo | W / E |
| Fit view | F |
| Delete, duplicate, group | Del, Ctrl+D, Ctrl+G |
| Toggle solid / hole | H |
| Undo / redo | Ctrl+Z / Ctrl+Y |
| Save / open | Ctrl+S / Ctrl+O |
| Sketch tools | L line, R rectangle, C circle, A arc, P polygon, S slot, X construction |

## Build from source

Requirements: Node.js 18 or newer, and the .NET 8 SDK (it can build the Windows app from Linux, macOS or Windows).

```sh
npm install
npm run build          # bundles the web app into dist/
cd win
dotnet build -c Release -o out   # makes out/ForgeCAD.exe with dist/ embedded
```

`npm test` runs the kernel and stress-solver checks in Node.

## How it is put together

- `src/kernel.js` - feature evaluation on OpenCascade through replicad (runs in a Web Worker)
- `src/fea.js` - stress solver (voxel bricks with incompatible bending modes, preconditioned conjugate gradients)
- `src/aero.js` - wind tunnel (WebGL2 lattice-Boltzmann)
- `src/ui/*` - viewport (three.js), sketcher, tools, timeline, panels
- `win/Program.cs` - the Windows host: a WebView2 window that serves the app from disk and gives it native Save dialogs

## Third-party software

See `NOTICES.md`.

## Native version (C++, no web engine)

`native/` is a ground-up native rewrite: C++17 with Qt 6 Widgets for the window and OpenCascade for geometry and drawing. Tools:

- Shapes, holes, groups, move, turn and resize handles, align, mirror, pattern, combine
- Sketches with snapping and typed sizes, extrude, revolve, loft, sweep
- Text in any font, hull, fillet, chamfer, shell, draft
- Screw holes (M2 to M12, heads, heat-set inserts) and real modeled threads
- Measure, section view, 3D print prep with overhang view, STEP, 3MF and STL export
- Stress test and wind tunnel

Builds are attached to the `native-latest` release. See `native/DESIGN.md` for how it is put together.

    cmake -S native -B native/build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build native/build
    native/build/ForgeCAD --selftest /tmp/forge-selftest

## License

Free for personal use. You may install and run it, but not copy, change, share or sell it. See [LICENSE](LICENSE). Third-party parts keep their own licenses.
