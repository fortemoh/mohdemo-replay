MoH Demo Replay — Linux Quick Start
===================================

Everything you need (the game engine, demo indexer, and FFmpeg) is already
included. You only need your own Medal of Honor: Allied Assault game files
(the folder that contains main/Pak0.pk3) and a Vulkan graphics driver
(Mesa or NVIDIA). Nothing in your game folder is ever modified.

How to run
----------
Option A — Run right here (portable):
  Double-click "MoH-Demo-Replay", or run ./MoH-Demo-Replay in a terminal.

Option B — Add to your Applications menu (no sudo needed):
  Run ./install.sh in this folder.
  To uninstall later, run ~/.local/share/mohdemo-replay/uninstall.sh

On first start
--------------
1. MoH Demo Replay checks common folders for your MOHAA files. If it asks,
   click Browse and select the folder that contains "main" (with Pak0.pk3).
2. Choose the folder containing your .dm3 or .dm_8 demos.
3. Double-click any demo to watch it, or filter and click "Record..." to
   export MP4 videos!

Need help?
----------
- "Vulkan" error: install Mesa's Vulkan driver (mesa-vulkan-drivers) or
  your NVIDIA driver.
- Report bugs or get the latest version:
  https://github.com/fortemoh/mohdemo-replay
