# GeoSim

Unreal Engine 5.8 plugin for generating Landscapes, satellite imagery materials, buildings, and roads from geographic data.

## Modules

- **DataProcessing** provides the abstract processing pipeline, results, errors, cancellation, progress, and asynchronous execution.
- **GDALBridge** loads and initializes GDAL and its supporting data, and provides dataset ownership helpers. **GDALLibrary** supplies the native SDK and packaging rules.
- **LandscapeGeneration** downloads and processes terrain and imagery in the editor.
- **BuildingGeneration** generates buildings from vector data.
- **RoadGeneration** imports road data and generates preview splines and road meshes.

## Generate a Landscape

1. Create an **ImagePipelinePreset** Data Asset with **Heightmap** output. Set its requested area, tile URL, zoom, and output options.
2. Place a **LandscapeGenerator** actor and assign the asset to **HeightmapPreset**.
3. Optionally create another preset with **Imagery** output and assign it to **ImageryPreset**. Set its imagery service URL and a separate PNG path. Use matching geographic bounds for texture alignment.
4. Click **Generate Landscape**. Downloading and GDAL processing run on the thread pool; Landscape creation and asset import run in the game-thread completion callback.

## Data Process

![Image data flow](Image_data_flow.png)
