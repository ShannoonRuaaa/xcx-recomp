# Contrast and saturation

In **F1 → Display → Picture**, the two sliders below Brightness adjust the SDR picture immediately.
Contrast (70–150%) moves colors away from or toward mid-gray. Saturation (50–200%) changes their
strength relative to gray. Both start at 100%. Return both to 100% to skip the adjustment pass.
They are disabled while HDR output is active. The values are kept for the next time you use SDR.

The display section of xcx.ini stores the percentages as `color_contrast` and `color_saturation`.
The game HUD changes with the picture. The F1 menu is drawn afterwards and keeps its own colors.

The pass in `runtime/vk_color.c` reads the cropped game image and writes an RGBA16F image before
FSR 1 or the final blit. Run `python tools/build_shaders.py` after changing the compute shader.
