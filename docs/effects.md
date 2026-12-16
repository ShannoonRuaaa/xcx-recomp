# Effects

Four settings change effects the game draws. They are the **Effects** group on the F1 menu's Graphics tab and the
`[graphics]` section of `xcx.ini`. All four apply at once while playing, change no game files and save nothing, and
need game version 2.0.0: on another version the rows stay in the menu, grayed out with "Needs game version 2.0.0.".

| Row | Key | Values | Default |
|---|---|---|---|
| Ambient occlusion | `ao` | `original`, `light`, `medium`, `strong`, `ray` | `original` (*Original*) |
| Bloom | `bloom` | `off`, `soft`, `original`, `strong`, `intense` | `original` (*Original*) |
| Camera rain droplets | `rain_droplets` | `0` (*Off*), `1` (*On*) | `1` |
| Depth of field | `bokeh` | `off`, `horizon`, `vista`, `portrait` | `off` |
| ↳ Sky (while on) | `bokeh_sky` | `0` (*Sharp*), `1` (*Soft*) | `0` |
| ↳ Clouds (while on) | `bokeh_clouds` | `0` (*Sharp*), `1` (*Soft*) | `0` |

At the defaults none of these run: no pass, no copy, no skipped draw. An unknown word means the default; the words
are lowercase, as above.

The game's draws these settings change are recognized by a hash of their guest shader code, so they are found the
same way on every continent, indoors and in cities. On a game version whose shaders differ, nothing is found and the
game's own picture stays.

## Ambient occlusion

The soft shading where surfaces meet: in corners, under ledges, between grass clumps and in leaves.

- **Original:** the game's own. It samples only six depth points per pixel and blurs across edges, which gives the
  soft dark halos around characters and grass and a shimmer at a distance.
- **Light:** our own occlusion with a 1 m radius: sharper, in creases only.
- **Medium:** a 4 m radius on half the samples and 1 m on the rest: broad shade under bushes and foliage, with the
  creases kept.
- **Strong:** the 4 m radius on every sample, at the full scene size instead of half: the deepest shade.
- **Screen-space rays** (`ao = ray`) give sharper shadows where objects meet the ground and lighter shade
  than Medium. In a grass field on an RTX 4090 at 2560x1440 they cost about 0.13 ms more per frame than Medium.
  Hidden or off-screen objects cannot cast shade, and thin leaves may flicker as the camera moves.
  This runs on Vulkan compute shaders without requiring hardware ray queries.

![A grassy scene with the game's own ambient occlusion.](images/effects-ao-original.webp)
*Ambient occlusion Original (grass distance 3x)*

![The same scene with Strong ambient occlusion and deeper shade.](images/effects-ao-strong.webp)
*Ambient occlusion Strong (grass distance 3x)*

<details>
<summary>Light and Medium</summary>

![The same scene with Light ambient occlusion.](images/effects-ao-light.webp)
*Ambient occlusion Light (grass distance 3x)*

![The same scene with Medium ambient occlusion.](images/effects-ao-medium.webp)
*Ambient occlusion Medium (grass distance 3x)*

</details>

<details>
<summary>Original and Screen-space rays in a second clearing</summary>

Look at the shade under the bushes in the foreground and around the rock beside the party.

![A grassy clearing with the game's own ambient occlusion.](images/effects-ao-ray-original.webp)
*Ambient occlusion Original (grass distance 3x)*

![The same view with Screen-space rays shading the bushes and the base of the rock.](images/effects-ao-ray.webp)
*Ambient occlusion Screen-space rays (grass distance 3x)*

</details>

There is no Off: the game lets its occlusion take at most about half of the ambient light, so without it the picture
looks the same as Original.

### How it works

`runtime/vk_ao.c`. After the G-buffer, the game draws its occlusion at half size into a two-channel target and blurs
it twice; the lighting pass then reads it. With Light, Medium or Strong, those three draws are skipped and our compute
passes take their place: 16 samples on a spiral disc from the scene depth, oriented by the surface normal
(`shaders/ao_main.comp`), then a depth-aware blur across and down (`shaders/ao_blur.comp`) so the shading doesn't bleed
over edges. Light and Medium write the result into the game's target, where the lighting reads it as before. Strong
works at the scene size, and the lighting pass's binding for that target is pointed at the full-size image instead.

Screen-space rays use the same half-size target and depth-aware blur as Medium. For each sample,
`runtime/shaders/ao_main.comp` reconstructs a position and normal from the depth buffer. It traces six
cosine-weighted rays over the surface hemisphere. Each ray tests up to seven positions against visible
depth, with shorter steps near the origin. The first hit darkens the ambient light according to distance.
The shader treats surfaces as thin layers to limit halos behind foreground objects. It uses no frame history.

Because the game caps occlusion at about half of the ambient light, a better occlusion alone barely shows. All four
custom modes also halve that cap in the lighting programs (a copy of their constants, bound in place of the
game's), which is what makes bushes, plants and corners read darker. In direct sunlight the change stays small, since
occlusion only darkens ambient light.

## Bloom

The glow around bright light: the sun, lamps, glowing parts. The game blurs the bright parts of the picture at three
sizes and adds them up with fixed weights before adding the glow to the scene.

- **Off:** no glow.
- **Soft:** half the game's glow, for a clearer picture (above all with HDR on).
- **Original:** the game's own.
- **Strong:** half again as much.
- **Intense:** twice the game's: big halos at night, and it can wash out a bright sunset sky.

![Primordia at dusk with no bloom glow.](images/effects-bloom-off.webp)
*Bloom Off, Primordia at 18:40*

![The same view with intense bloom and large halos.](images/effects-bloom-intense.webp)
*Bloom Intense, Primordia at 18:40*

<details>
<summary>Every value</summary>

![The same view with soft bloom.](images/effects-bloom-soft.webp)
*Bloom Soft, Primordia at 18:40*

![The same view with the game's own bloom.](images/effects-bloom-original.webp)
*Bloom Original, Primordia at 18:40*

![The same view with strong bloom.](images/effects-bloom-strong.webp)
*Bloom Strong, Primordia at 18:40*

</details>

### How it works

The draw that sums the three blur sizes reads their weights from its constants (0.2, 0.1, 0.1 in the field). For any
level other than Original, a copy of those constants with the weights scaled (0, 0.5, 1.5 or 2) is bound in place of
the game's for that draw (`bloom_scale` and `bloom_copy` in `runtime/vk_exec_draw.c`). No pass is added.

## Camera rain droplets

In rain the game draws round droplets in a small space just in front of the camera. They follow the view, and on
screen they land on distant ledges and cliffs as big blobs. **Off** leaves those draws out; the falling rain and the
splashes on the ground near you stay. A New LA effect that uses the same shader with a different texture is not
affected.

![A far ledge in the rain, the brightest of 12 frames, with a spray of round droplets on it.](images/effects-rain-on.webp)
*Camera rain droplets On: the brightest of 12 frames, droplets on the far ledge*

![The same ledge, the brightest of the same 12 frames, with no droplets.](images/effects-rain-off.webp)
*Camera rain droplets Off: the brightest of 12 frames*

## Depth of field

Softens what is far away while you play, with disc-shaped bokeh on far lights, so the background feels further away.

| Step | Starts softening at | Fully soft from |
|---|---|---|
| Horizon | about 800 m | about 3000 m |
| Vista | about 300 m | about 1500 m |
| Portrait | about 100 m | about 600 m |

![A view of Kings Falls with everything sharp.](images/effects-dof-off.webp)
*Depth of field Off, Kings Falls*

![The same view with Portrait depth of field, the far land strongly blurred.](images/effects-dof-portrait.webp)
*Depth of field Portrait, Kings Falls*

<details>
<summary>Every value</summary>

![The same view with Horizon depth of field.](images/effects-dof-horizon.webp)
*Depth of field Horizon, Kings Falls*

![The same view with Vista depth of field.](images/effects-dof-vista.webp)
*Depth of field Vista, Kings Falls*

</details>

- **Sky:** Sharp (default) keeps the sky (space, the moons, the stars) as the game draws it while the far land softens
  into it; Soft blurs it too.
- **Clouds:** Sharp (default) keeps the clouds sharp, also over far land; Soft blurs them.

![A night sky with clouds and stars, no depth of field.](images/effects-dof-sky-off.webp)
*Depth of field Off, midnight*

![The same night sky with Portrait depth of field and a blurred sky and clouds.](images/effects-dof-sky-soft.webp)
*Portrait, Sky and Clouds Soft, midnight*

<details>
<summary>Every value</summary>

![The same night sky with Portrait depth of field and a sharp sky and clouds.](images/effects-dof-sky-sharp.webp)
*Portrait, Sky and Clouds Sharp, midnight*

</details>

The interface is drawn after this, so menus, the map and the HUD are never blurred; markers the game draws into the
scene itself are. Cutscenes get it too, on top of the game's own depth of field there, which is left as it is.

### How it works

`runtime/vk_bokeh.c`, at the point in the frame where DLSS runs: the light target holds the finished picture and the
depth buffer still holds the frame's scene. Three compute passes: the picture at half size in linear light, with each
pixel's blur radius from its distance (`shaders/bokeh_down.comp`); a disc gather at half size that keeps sharp near
objects out of the blur behind them (`shaders/bokeh_blur.comp`); back to full size, keeping the game's own pixel wherever
the radius is under half a pixel (`shaders/bokeh_comp.comp`). The radius follows the scene height, so the look is the
same at every resolution, render scale and console mode.

The game projects with an infinite far plane, so the sky is where nothing wrote depth. The clouds are one shader drawn
in their own pass after the sky; with Sky or Clouds at Sharp, the light target is copied just before and after it to
keep the clouds apart.

## Cost

Measured on an RTX 4090 at 2560x1440 with a 144 fps limit, the GPU's own time per frame (timestamps), each level
against the default on the same save:

| Setting | GPU time per frame |
|---|---|
| Ambient occlusion Light, Medium | +0.13 ms (3.52 → 3.65 ms) |
| Ambient occlusion Screen-space rays (grass field, compared with Medium) | +0.13 ms (2.73 → 2.86 ms) |
| Ambient occlusion Strong | +0.62 ms (3.52 → 4.14 ms, about +18 %) |
| Depth of field Horizon, Vista | +0.11 to +0.12 ms (3.11 → 3.22-3.23 ms) |
| Depth of field Portrait | +0.17 ms (3.11 → 3.28 ms) |
| Bloom (any level) | none: three constants of a draw the game makes anyway |
| Camera rain droplets Off | none (draws left out) |

All of them held 144 fps. At the game's 60 fps cap none of them changed the frame rate or the frame time. Depth of
field's work images (at 1440p about 83 MB, or 44 MB with Sky and Clouds both Soft) and ambient occlusion's (about 11 MB at Light, Medium and Screen-space rays, 44 MB at Strong) are freed when they are turned off.

On a Steam Deck the same rows cost more of the GPU (Ambient occlusion Strong about +4.4 ms, depth of field about +1 ms)
but hardly any frames. The recommended values and the measurements are in the Steam Deck guide:
[step 4](steam-deck.md#recommended-setup) and [Graphics rows](steam-deck.md#graphics-rows).

## Limits

- **Game version 2.0.0 only.** Ambient occlusion, bloom and the rain droplets find the game's shaders by their guest
  code; on another version nothing is found and the game's own picture stays. Depth of field finds the scene by its
  targets instead, so on another version it stays off in code too, also when `xcx.ini` or the environment sets it.
- **Ambient occlusion** shows most on vegetation and in shade; in sunlit streets and open vistas it changes little.
- **Depth of field** also softens markers the game draws into the scene (not the HUD).
