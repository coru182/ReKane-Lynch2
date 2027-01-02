reLynch - Kane & Lynch 2: Dog Days (Xbox 360), recompiled for the PS5
=====================================================================

An unofficial fan port: the Xbox 360 game's code, statically recompiled into a native PS5 app. Not an emulator.
No game files are included.

WORK IN PROGRESS: this build is for testing the port, not for playing.

Install
-------
1. Unzip PPSA99072-<version>.zip on your computer. You get a folder named PPSA99072.
2. Copy the whole PPSA99072 folder to /data/homebrew/ on the PS5 (ps5upload or FTP).
   ShadowMountPlus adds a "reLynch" tile to the home screen (give it about 30 seconds).
3. Create the folder /data/relynch/ and copy your disc image (the .iso) into it. The game plays from it directly:
   keep it there. (Or copy the files extracted from it into /data/relynch/game/, default.xex and everything next
   to it, and no .iso is needed.)
4. Start the reLynch tile. A log is written to /data/relynch/log.txt.

Co-op (split-screen)
--------------------
Controller 1 is the user who started the app. For player 2 (up to 4), turn on another DualSense and sign in a
PS5 user or a guest with it, before or while the game runs. Each signed-in user's controller becomes the next
Xbox 360 controller.

Buttons: Cross = A, Circle = B, Square = X, Triangle = Y, Options = Start, touchpad = Back.

To update, copy the new PPSA99072 folder over the old one. Your files in /data/relynch/ are kept.
