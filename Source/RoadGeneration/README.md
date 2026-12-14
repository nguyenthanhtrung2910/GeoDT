# RoadGeneration

Editor module in GeoSim. It uses DataProcessing, GDALBridge and the project RoadBuilder plugin.

1. Place a RoadGenerator actor and assign the LandscapeGenerator used for your terrain.
2. Click **Generate Overpass Query**. The query uses the heightmap preset bounds, converted to EPSG:4326, rounded outward in south/west/north/east order.
3. Run that query in Overpass and export OSM XML including referenced nodes. Query generation does not download data.
4. Create a Data Asset of class RoadPipelinePreset. Set OSMFile and assign the preset to RoadGenerator.
5. Generate the referenced landscape, then click **Generate Road Splines**.
6. In RoadPipelinePreset, assign **RoadBuilder > Road Style** (for example RoadBuilder's `Street-Main-4-Lanes`). Enable plugin content in the asset picker if necessary.
7. Click **Generate Roads from Preview Splines** on RoadGenerator. This builds the current spline vertices with the chosen lane style (missing lane shapes resolve from RoadBuilder global defaults without changing the style asset) and terrain heights into a dedicated RoadScene owned by the generator. Regeneration replaces only that generated network and supports undo.

Splines generated before node tracking was introduced must be regenerated once. OSM node IDs are persisted per spline vertex; generated clipping endpoints have ID zero. Roads split at shared nodes with three or more incident arms (including T junctions at interior way nodes). Closed ways are split into open RoadBuilder sections as needed. Shared endpoint nodes with exactly two incident arms are merged into one continuous road before junction splitting. Chains merge regardless of each source way's direction, and all source way IDs are retained on the generated road. Three-arm T-junctions and four-arm crossings remain junctions. Clipped endpoints (ID zero) and coincident points with different node IDs are not merged. Geometric crossings with different node IDs never create a junction. RoadBuilder's native solver may combine nearby junctions when their extents overlap. Moving a shared spline node requires moving all its copies to the same position; inserting or deleting spline points requires regenerating to restore node identity. RoadBuilder mesh generation uses the vertex polyline, matching the generated linear splines.

Imports only vehicle-road highway classes: motorway, trunk, primary, secondary, tertiary (and their links), unclassified, residential, living_street, service, track and road. Footways, paths, cycleways, pedestrian ways, steps, construction and proposed roads are excluded. Ways with active bridge or tunnel tags are also excluded; explicit no/false/0 values remain eligible. The generated Overpass query applies the same policy, and import enforces it for existing OSM files even with a broad AttributeFilter. Narrow AttributeFilter to select fewer classes. The default layer is GDAL's `lines` layer.

FRoadPipeline returns Output as an array of FRoadSplinePath. Each path contains source feature ID, attributes, centimeter points relative to the selected projected CRS origin, and a closed-loop flag. Open ways retain point order; loops omit the duplicate closing node. The pipeline can also normalize Overpass inline node coordinates without modifying the source file. Configure copies file/filter/coordinate options; the caller supplies Params.TargetCRS and Params.Origin from the landscape before Run.

The actor projects each source vertex onto collision of the selected landscape and creates persistent, linear USplineComponents owned by the generator. Regeneration replaces its previous splines and supports editor undo. Import/validation failure preserves previous results. Ways are clipped to the loaded landscape collision bounds. Boundary crossings produce endpoints on the original road segments; exit/reentry produces separate splines. Pieces missing landscape collision are skipped by default; disable bSkipUncoveredRoads to stop generation instead. OSM segments are not densified between nodes. RoadGenerator always uses the east/south orientation required by the referenced landscape; bInvertY applies only to standalone pipeline callers.

The spline stage produces centerlines. The RoadBuilder stage produces styled road and junction meshes. Bridge and tunnel ways are excluded. Ground-road vertices are placed on terrain plus PreviewHeightOffsetCm. ElevationCm applies to pipeline output before terrain placement.

Build: GeoDTEditor Win64 Development. Automation group: GeoSim.Roads (OSM import, Overpass bounds, clipping, terrain placement, RoadBuilder meshes/shared-node junctions, regeneration and undo).

## RoadBuilder shape controls

Change these in RoadPipelinePreset and click **Generate Roads from Preview Splines** again (no OSM reimport is needed):

- **Generate Junctions** enables shared-node junction meshes.
- **Junction Radius Cm** sets the requested corner and connector radius. Available road lengths can limit the final corner radius.
- **Road Width Scale** multiplies all style lane widths in a temporary style copy.
- **Smooth Road Curves** rounds interior bends; off preserves the imported polyline.
- **Road Bend Radius Cm** caps the bend radius; larger values round more widely, subject to neighboring segment lengths.
- **Road Curvature Blend** selects circular arcs at 0, spiral transitions at 1, or a mixture between them.
- **Height Smoothing Range Cm** softens height changes when road curve smoothing is enabled.

Smoothing may cut across original bends; section endpoints and shared junction node positions stay fixed. Width and radius values are validated before replacing an existing network.

## Direct pipeline generation

**Generate Roads from OSM** runs the OSM pipeline, clips and projects its output onto the referenced landscape, and passes those paths directly into RoadBuilder. It creates no USplineComponents. Assign a landscape generator, OSM preset and Road Style, then use this button; no preview step is required. Existing preview components are left untouched.

For editing previews, use **Generate Road Splines**, adjust them, and click **Generate Roads from Preview Splines**. Both routes use the same path validation, continuation merging, shared-node junctions, shape controls and undo behavior. Pipeline or placement failure keeps the existing generated network.

**Remove Generated Roads and Splines** deletes this generator's generated RoadBuilder network (including junction links, props and grounds) and preview spline components. Native Landscape splines remain in place and are managed separately by their own buttons. It clears the result references, supports undo, and works without an assigned preset or landscape generator. Other road scenes and untracked spline components are kept.

When generating roads, input validation finishes first, then the previous generated network is deleted before any new network actors are spawned. Deletion and creation share one undo transaction. If actor creation fails after deletion, undo restores the previous network.

## Landscape splines from generated roads

Click **Create Landscape Splines from Generated Roads** after generating RoadBuilder roads. It samples final RoadBuilder geometry, including junction connector curves, rather than imported preview components. Set **Landscape Spline Width Percent** (100% matches the generated full road width at each sample, including width scaling), **Landscape Spline Side Falloff Cm**, and **Landscape Spline Point Spacing Cm** on RoadGenerator in Details.

Creates native Landscape control points and connected segments on the referenced landscape. Regeneration replaces only this generator's native splines; unrelated landscape splines are preserved. Road regeneration and road removal leave these native splines unchanged; only the Landscape spline create/delete buttons manage them. All changes support undo. Standard Landscape spline raise/lower settings are enabled; reserved spline layers follow Unreal's normal spline update behavior.

**Delete Generated Landscape Splines** removes only this generator's tracked native Landscape control points and segments, retaining road meshes, preview splines, and manually authored Landscape splines. It supports undo and works without a preset. Creating Landscape splines already deletes the previous tracked set before creating replacements.

**Landscape Spline Height Offset Cm** moves generated Landscape spline points vertically relative to the final RoadBuilder road surface baseline: positive raises them, negative lowers them, and zero follows the road elevation. The offset is applied in world centimeters after the road actor transform. Recreate Landscape splines to apply changes.
