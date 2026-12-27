# Contributing

Bug reports and fixes for the Mac, iPhone and iPad versions are welcome. `README.md` has the build commands and the options.

## Where a change belongs

- **The port** (this repository): the platform layer in `macos/`, and changes to the game itself, made in place in `game/`,
  `ls3df/` and `rw_data/`. There is no Windows build here, so nothing needs a switch between the two.
- **The decompilation** ([Marvisak/mafia-re](https://github.com/Marvisak/mafia-re)): anything about matching the original
  program, and the Windows build. Its version of a file shows what the original did where the port's differs.

The comments with the original's addresses (`// FUNCTION:`, `// GLOBAL:` and so on) are there to find the same place in the
decompilation: please leave them. `docs/game-files.md` and `docs/ls3df-files.md` map the source files to the original's.

## Rules

- **No game data**: no archives, models, textures, sounds, saves or original programs, in commits, issues or releases.
- **Keep the original's behaviour.** Fix what is broken. Make what is a matter of taste an option, off by default.
- **One change in each commit**, with a message that says what was wrong, why, and what happens now. No spoilers of the
  story.

## Reporting a bug

Say which version of the port, which Mac or iPhone and system, and which edition and language of the game you have, which
options were on, and how to get to the place. `log.txt` and a screenshot help. Please describe a save instead of
attaching it.

## Testing a change

Run the game without its window, with a profile of its own so that your saves stay as they are:

```sh
./build/macos/Mafia --assets "/path/to/Mafia" --profile build/test-profile --headless --no-movies --no-sound --tutorial \
  --frames 200 --step-ms 16 --capture build/last.png
```

Changes to shared code should build for Apple Silicon, Intel and iOS. Say what you tried and what you only built.
