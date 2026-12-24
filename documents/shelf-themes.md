<!--
SPDX-FileCopyrightText: 2026 shadPS4 Emulator Project
SPDX-License-Identifier: GPL-2.0-or-later
-->

# Console Shelf themes

The Console Shelf (the default home view) draws an animated background described by a
`theme.xml` file. Themes live in `<user dir>/custom_themes/shelf/<folder>/` and can be downloaded
from a catalog inside the app (**Themes** tile in the System category).

## theme.xml

```xml
<shelfTheme name="Aurora" author="you" version="1">
  <!-- Colors accept #RRGGBB, #RRGGBBAA or Qt color names. -->
  <colors accent="#3d8bff" text="#ffffff" subtext="#b0c4de" panel="#00000096"/>

  <!-- Layers are painted in order, first one at the back. -->
  <background>
    <layer type="gradient" from="#0a1030" to="#1e3a6e" angle="70"/>
    <layer type="image" src="stars.png" scroll-x="12" scroll-y="0" opacity="0.6"/>
    <layer type="video" src="loop.mp4" loop="true" opacity="0.8"/>
    <layer type="shader" src="background.glsl" scale="0.5"/>
    <layer type="gameart" opacity="0.45" blur="8"/>
    <layer type="waves" color="#78b4ff" count="4" amplitude="36" speed="0.25" opacity="0.18"/>
    <layer type="particles" color="#c8e1ff" count="70" size="1.5-4.5" speed="8-28"
           direction="up" opacity="0.55"/>
    <layer type="vignette" opacity="0.7"/>
  </background>

  <music src="music.mp3" volume="0.3"/>
  <sounds navigate="move.wav" accept="ok.wav" back="back.wav"/>
</shelfTheme>
```

| Layer       | Attributes                                                                    |
|-------------|-------------------------------------------------------------------------------|
| `gradient`  | `from`, `to`, `angle` (degrees)                                               |
| `image`     | `src`; `scroll-x`/`scroll-y` in px/s tile and scroll it, otherwise it covers the screen |
| `video`     | `src`, `loop`                                                                 |
| `shader`    | `src` (a `.glsl` file), `scale` (0.1-1, render resolution; default 0.5), `common`, `channel0`-`channel3`, `<buffer>` children (see below) |
| `gameart`   | `blur`; shows the selected game's `pic1.png` with a crossfade                 |
| `waves`     | `color`, `count` (1-12), `amplitude`, `speed`                                 |
| `particles` | `color`, `count`, `size` and `speed` as `min-max`, `direction` = up, down, left, right or float |
| `vignette`  | none                                                                          |

Every layer accepts `opacity` (0-1). Paths are relative to the theme folder. Sounds must be WAV.
An optional `preview.png` in the folder is shown in the theme list.

## Shader layers

A shader layer runs Shadertoy-style GLSL: write `void mainImage(out vec4 fragColor, in vec2 fragCoord)`.
Shaders from shadertoy.com work after pasting, including multipass ones (see below). Available inputs:

| Uniform | Meaning |
|---------|---------|
| `iResolution`, `iTime`, `iTimeDelta`, `iFrameRate`, `iFrame`, `iMouse`, `iDate` | Same as Shadertoy |
| `iChannel0`-`iChannel3` | Whatever the pass's `channelN` attribute names (below). By default the Image pass gets the selected game's background art (`pic1.png`) on `iChannel0`, black if the game has none |
| `iChannelResolution`, `iChannelTime`, `iSampleRate` | Same as Shadertoy |
| `iAccent` | The theme accent colour as `vec3` |
| `iSelection` | Index of the selected game, handy for transitions |

The emulator compiles it as GLSL 3.30 core (or ES 3.00), so use `texture()`, not `texture2D()`.
### Multipass (Common, Buffer A-D)

Shadertoy's Common and Buffer A-D tabs map to extra files:

```xml
<layer type="shader" src="background.glsl" common="common.glsl" channel0="B" scale="0.5">
  <buffer id="A" src="bufferA.glsl" channel0="A" channel1="gameart"/>
  <buffer id="B" src="bufferB.glsl" channel0="A"/>
</layer>
```

- `common` is pasted in front of every pass.
- Buffers run every frame in order A, B, C, D, then the Image pass (`src`). Each renders at the layer's `scale` into a 16-bit float target (8-bit if the GPU can't).
- `channel0`-`channel3` on the layer (Image pass) or on a `<buffer>` choose what `iChannelN` reads: `A`-`D` (that buffer's latest output; a buffer reading itself gets its previous frame, like Shadertoy), `gameart`, or `none` (black). Unset channels are black, except the Image pass's `channel0`, which defaults to `gameart`.
- Buffers start cleared to zero; `iFrame` restarts at 0 when the shelf is resized.
- Not supported: cubemap passes, sound, keyboard, and textures/videos from Shadertoy's channel picker.

A shader that fails to compile is skipped and the error is written to the log.

`documents/shelf-theme-generator/index.html` (hosted at https://diegolix29.github.io/shadlix-shelf-themes/) is a Shadertoy-like editor for all of this: live preview
with the shelf drawn over it, layer controls, presets, and a **Download theme .zip** button.

## Catalog

The catalog URL (editable in the Themes dialog) points to an XML index:

```xml
<shelfThemes>
  <theme name="Aurora" author="you" version="1"
         description="Northern lights with slow waves"
         preview="previews/aurora.png"
         url="themes/aurora.zip"/>
</shelfThemes>
```

`url` and `preview` may be absolute or relative to the catalog URL. The zip must contain a
`theme.xml`, either at its root or inside one folder.

## Controls

| Action                  | Controller          | Keyboard          |
|-------------------------|---------------------|-------------------|
| Move                    | D-pad / left stick  | Arrow keys        |
| Play / select           | Cross               | Enter, Space      |
| Back                    | Circle              | Esc, Backspace    |
| Game options menu       | OPTIONS             | Menu key, right click |
| Game settings           | Triangle            | F2                |
| Patches & cheats        | Square              | F3                |
| Global settings         | SHARE / touchpad    | F1                |
| Previous / next category | L1 / R1            | Page Up / Down    |
| Jump 6 games            | L2 / R2             | Home / End go to the first / last one |
| Search                  | Cross on the search box | Just start typing |

Games are shown in a carousel, one category at a time: Favorites, Last Played, your collections,
All Games, Never Played, then one per compatibility status and region. Empty categories are left
out. The first category, **System**, has a tile for Settings, Themes, Controllers and the other
emulator options, which open like a game. Left/Right moves the carousel, L1/R1 changes category,
Down goes to the buttons of the selected tile, Up goes to the search bar, and Circle returns to the
first games category. The search bar has the search box, the A-Z toggles
(several letters can be on at once, **A-Z** clears them) and the sort order. Collections are created
from a game's options menu.

Settings, game settings and cheats/patches open inside the shelf:

| Action                  | Controller          | Keyboard          |
|-------------------------|---------------------|-------------------|
| Move / change a value   | D-pad / left stick  | Arrow keys        |
| Edit / open the list    | Cross               | Enter, Space      |
| Switch tab              | L1 / R1             | Page Up / Down    |
| Save                    | OPTIONS             | Menu key          |
| Close                   | Circle              | Esc, Backspace    |

The color slider in the top bar shifts the hue of the whole theme, including images, videos and
shaders. It snaps to the position that shows the theme's original colors.

Cross and Circle follow the X/O swap setting. In dialogs and menus the controller works too:
the D-pad moves focus, Cross activates, Circle closes, and L1/R1 switch tabs.

Themes, Controllers, Keyboard and Hotkeys open as full pages. The D-pad or arrow keys move to the
nearest control, and left/right change a focused slider. While a button is waiting for a new mapping,
the controller only sets the mapping.

The classic list and grid views are under **View > Console Shelf** (uncheck it) or
**View > Game List Mode**.
