# DAZ Quick / Tasha Pose

Start with [current status](docs/status.md) and the [user guide](README.md). This standalone Windows project lives at `V:\tools\daz-quick`. The native plugin currently embeds that path. Its Git repository is [lacucaracha421/daz_simple](https://github.com/lacucaracha421/daz_simple).

The repository is public. Keep SDKs, the generated layout, models, textures, poses, builds, screenshots, setup records and machine-local notes out of Git. Check the actual staged files before publishing. Link only tracked files in shared documentation. Keep private installation history under `docs/local/`.

- Use [the native build and verification guide](docs/development.md) for the SDK plugin. The root build script builds the older launcher and rewrites the shared layout. Keep that launcher, its shortcut and existing user files intact.
- Identify running DAZ instances, the loaded plugin path and the installed DLL before changing the environment. Preserve unsaved scenes. A build updates only `build\`. Installation, closing user windows, replacing models and writing user poses are separate operations.
- Use `TashaPoseSDKLab` and `test\native-poses\` for interactive checks. Lab shares the installed DLL, model and layout with the normal SDK instance. Never assume that it tests an uninstalled build. The normal SDK instance and the old launcher share `poses\`.
- Read [the pose contract](docs/pose.md) before changing sliders, presets, rig mapping or persistence. Review both hosts when editing `ui/panel.h`. Use the existing SDK and Qt files. Keep original assets and run any conversion experiment on a copy.

## Keep documentation current

Update the affected pages in the same change. Write Korean user and technical guides in concise 한다체. Preserve the spelling of actual controls, file names, commands and log messages.

| If this changes | Update |
| --- | --- |
| Launch, controls or user-visible behavior | [README.md](README.md) |
| Build, environment, troubleshooting, validation or conversion | [Development](docs/development.md) |
| Commands, ranges, mappings, save format or compatibility | [Pose contract](docs/pose.md) |
| A milestone, a decision or a known limitation | [Status and dated evidence](docs/status.md) |

Keep proposals distinct from approved work. Check affected links and commands. Separate source inspection, build results, deployed DLL identity and observed DAZ behavior. Preserve dated evidence and note what remains untested.
