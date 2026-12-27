# LuminaAR Studio

Real-time desktop AR webcam filter, 3D face-mesh makeup, and beauty studio written in **C++17 + OpenGL 3.3 + GLSL + ONNX Runtime + Native Windows Media Foundation + Dear ImGui**.

Engineered for live video, streaming, and gameplay on **any PC** — zero Python runtime, zero Electron overhead, and zero OpenCV dependencies.

---

## Key Features

### Modular 4-Layer Composable Studio
Mix and match every layer independently inside a dark studio dock alongside an unobstructed 16:9 HD camera stage and a live Expressions HUD:
* **Layer 1 — Post-Composite Filters, Art Styles & Standalone Film Grain (Graded ABOVE Makeup & Props):** `SNOW Milky`, `Berry Milk`, `Vintage 35mm`, `Soft Pro-Mist`, `Sakura Dream`, `Fuji Classic`, `Cool Editorial`, `Comic Ink`, `Manga Tone`, `Pop Art`, `Anime Paint`, `Neon Sketch`, and `Cyber Neon`, plus independent **Film Grain** combinable with any filter.
* **Layer 2 — Independent 3D Face-Mesh Makeup (Presets + Custom Color Pickers):**
  * Presets including **Anime Doll**, **Coquette**, **Y2K Frost**, **SNOW Natural**, **SNOW Idol**, **Goth Glam**, **Sunkissed**, **Peach Daily**, **Bare Face**, and a personalized **Custom** mode with live RGB color pickers for lips, eyeshadow, aegyo-sal, blush, eyeliner, and freckles.
  * Every component is independently tunable (`0.00` = off): **Eyeliner** (complete joined concave cat-eye wing with hardware `fwidth()` anti-aliasing and camera-black-level matched velvet ink), **Wing Size**, **Inner/Lower Liner** (tear-duct point + smoky outer-lower shadow), **Upper 3D Manga Lashes** & **Lower 3D Anime Lashes** (curved 3D textured lash ribbons that lift in profile and pitch naturally on blink), **Eyeshadow**, **Aegyo-Sal**, **Cheek Blush**, **Nose Blush**, **Warm Skin-Tone Cinnamon Freckles**, **Lip Tint** (zero-lag inner-lip gap protection so lipstick never bleeds onto teeth), and **Lip Gloss**.
* **Layer 3 — Independent 3D AR Props & Decals:** True 3D face-mesh-wrapped **Nose Band-Aid**, 3D modeled **Heart Glasses** with curved temple arms, **SNOW Bokeh Heart Crown**, **Soft Kitty 3D**, **Teddy Bear**, **Strawberry Bunny**, **Golden Puppy**, **Fluffy Neko**, **Butterfly Fairy**, **Star Cheek**, **Cyber Visor**, **3D Circuits**, **Devil & Fire**, and **Angel Halo** — plus optional face warps (`Anime Eyes`, `Big Head`, `Tiny Face`, `Swirl`, `Mirror`).
* **Layer 4 — Subtle Video Beauty Retouch:** Edge-preserving bilateral **Skin Smooth**, C2-smooth headset-safe **Face Slim**, and **Subtle Eyes**.

### High-Speed Local AI Tracking & Occlusion
* **Native HD 1080p/720p Capture (`CameraCapture`):** Multithreaded Windows Media Foundation capture enumerating native sensor formats at 30 FPS.
* **Dual-Mode ONNX Runtime Tracking (`FaceTracker`):**
  * **HD 10ms Mode:** BlazeFace Short-Range + 256×256 **478-Point Attention Face Landmarker** for sub-pixel eyelid, lip, and profile precision across diverse eye shapes.
  * **Turbo 3ms Mode:** Live-switchable 192×192 Face Mesh for ultra-low CPU load on any laptop.
  * **Velocity-Predicted ROI + One-Euro Filtering** (extra-responsive cutoffs on eyelids, outer canthus, brow tails, and lips) + **Zero-Slip Frame Sync**.
  * **Universal Self-Calibrating Eye-Shape Blink Tracking** adapting automatically to each user's natural eye aspect ratio.
* **Real-Time Hand / Object Occlusion & 3D Self-Occlusion:**
  * Asynchronous `selfie_multiclass_256x256` semantic segmentation masks out hands, fingers, bangs, and foreground objects over the face while keeping headsets from slicing animal ears.
  * Watertight 24-bit OpenGL Depth Occluder hides far-eye makeup, wings, and temple arms naturally behind the 3D nose bridge during steep head turns.
* **Live Expressions HUD & PNG Snapshots:** Real-time telemetry meters (`Mouth Open`, `Smile`, `Eyebrows`, `Left/Right Wink`) and one-click PNG snapshot capture.

---

## Quick Start (Windows)

### Prerequisites
* **Visual Studio 2022** (or Build Tools) with *"Desktop development with C++"*
* **CMake 3.20+** and **Git**

### Build & Run
All dependencies (**GLFW**, **GLM**, **Dear ImGui**, **stb**, **ONNX Runtime**, and all **ONNX AI models**) are fetched automatically by CMake:

```powershell
.\build.ps1 -Run
```

> If PowerShell blocks local scripts, run once in your terminal:
> `Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass`
