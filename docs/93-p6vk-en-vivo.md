# 93. P6VK en vivo: 2D y 3D

`runtime/common/p6vk2d.c`, `p6vk2d_fast.c`, `p6vk3d.c`; shaders `p2d*`, `p2df*`, `p3d.vert`.

- P6VK está apagado por defecto (en el equipo rinde menos que el GE); `PES6_P6VK=1` lo enciende; `PES6_P6VK=exact` usa el 2D exacto; `PES6_P6VK3D=0` deja el 3D en la vía del GE.
- 3D: triángulos y tiras con textura (con mipmaps), huesos, luces, niebla y dithering en la GPU.
- Siguen en la vía del GE: piezas sin textura (en pantalla ancha ocultaban la lluvia), sombreado plano,
  morphs, mallas de mods y estados de mezcla que la GPU no expresa.
- Sin medir: FPS en teléfono. Sin probar: GE asíncrono en Android con P6VK.
