# Heroes3D Renderer

Draws the adventure map and the battles of _Heroes of Might and Magic III_ in 3D: hills, forests, shadows, moving water and smoke. The creatures,
heroes and buildings stay the pictures their artists painted. This is the renderer of [Heroes3D](https://github.com/flamacore/heroes3-hd2d) as a
library of its own, for the open source engine [VCMI](https://github.com/vcmi/vcmi).

It contains no files of the game and knows nothing about VCMI. The program describes what is on the screen in a `hd::World` (`scene.h`) and gets
a texture back.

## Use

```cmake
add_subdirectory(hd2d)
target_link_libraries(your_program PRIVATE hd2d)
```

| Function (`gfx.h`, `gl.h`) | |
| --- | --- |
| `gl_init(get)` | Loads the functions of OpenGL. `get` finds one by its name; with Metal it is `metal_function`. |
| `hd_init()` | Compiles the shaders. Like `gl_init`, it returns `false` if the device can't do it. |
| `hd_upload(world)` | Sends changed pictures and map data to the graphics card. |
| `hd_render(world, width, height, now)` | Draws one picture and returns its texture. |
| `hd_camera()` | The camera of the last picture, to find out what is under the mouse. |

The settings are in `config.h`. All functions need a current OpenGL context.

## Requirements

- C++20 and CMake
- OpenGL 4.1, OpenGL ES 3.2, or Metal on a Mac, iPhone or iPad with an A11 processor or newer. `apple/` provides the OpenGL functions with Metal.

## Licence

[MIT](LICENSE). The headers in `khronos/` are by the Khronos Group and have their own licence at the top.

This is a fan project. Neither Ubisoft nor the VCMI team made or endorse it.
