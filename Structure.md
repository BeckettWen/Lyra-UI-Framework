# Lyra UI Framework Project Structure

## Overall Pipeline Structure
### Public APIs: inside the "include/' folder, inside which is the overall portal for the functions and interfaces
- Lyra.hpp: the unified public api portal
- Lyra\renderers: the header file for the metal renderer and the vulkan renderer
- lyra\core: the core files to make the render execute normally and functional
- lyra\components: the optional components that the user can choose whether to compile into the framework or not

### Implementations: inside the "src\" folder, inside which is the all implementations of the framework
- core/ : the implementation of those core api files, which to make the whole framework functional
- components/ : the implementation of the optional components
- renderer/ : the implementation of the vulkan and the metal renderer

### Apps, resources and tests: the 'app/' folder, inside which is the preset tests and demo apps
- 

## Render Engine:
For macOS (Metal Renderer): 
For General System (Vulkan Renderer): 

