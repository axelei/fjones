This mod changes nothing. It shows where mods go.

A mod is a folder inside "mods". Copy this folder, give the copy a short
name (8 letters at most, for DOS) and put your files in it:

  mods/mymod/mod.ini            name, author and description (optional)
  mods/mymod/rules.ini          monsters, weapons, levels...
  mods/mymod/maps/level01.map   replaces our level 1
  mods/mymod/maps/arena.map     a new deathmatch arena
  mods/mymod/textures/...       new or redrawn wall pictures

Playing with mods, 16 MB of memory is recommended on DOS (the game itself
needs 8 MB). The other systems have enough.

Turn mods on and off, and set their order, in Options > Mods. Changes
count the next time the game starts. You can delete this folder.

To try a first change, make a file "rules.ini" in your folder with:

  version = 1
  [ammo]
  bullets = 400

How to make maps, pictures and sounds, with the converter:
https://github.com/axelei/fjones/blob/main/docs/MODDING.md
