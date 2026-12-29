# BassLayerAlign
*by Unstop* · [Português](README.pt-BR.md)

Glues any layer (bass shots, a second synth) to your main bass so they sound like one bass. VST3 for Windows 64-bit.

![BassLayerAlign](docs/screenshot.png)

## Install
Download **BassLayerAlign-Setup.exe** from the [latest release](https://github.com/brunoherrman/basslayeralign/releases/latest), close your DAW and run it. The installer has no paid certificate yet, so Windows may show a warning. Later versions arrive through the update button in the plugin.

## Use
**On the layer** (`On layer`): put it on the layer or on the shots group and choose the main bass as its sidechain. Leave AUTO on.

| | |
|---|---|
| Low cut, Split | follow the note, so the low end belongs to the bass only |
| Level, EVEN | hits match each other and stay under the bass |
| Phase | turns the shared band of each hit to add up with the bass |
| Tune | `fine` fixes small detuning, `to note` moves the hit to the bass note |

**On the bass** (`On bass`): evens out the notes. One fixed gain per note, changed only between notes: phase and tone stay as they are. No sidechain needed.

**On the kick** (`Kick tap`): the sound is untouched; the kick shows up in the Wave view of the other copy.

`Mix` looks ahead 360 ms (530 ms with Tune) and the DAW compensates. `Live` has no latency and does less.

## Known limits
- Used in Ableton Live only so far. No Mac version.
- Tied notes with no gap at all are harder to tell apart, so EVEN may leave some of them as played.

## Build
Visual Studio 2022 and CMake 3.22+. JUCE 8.0.15 is downloaded, or pass `-DJUCE_DIR=...`.

```
cmake -S plugin -B plugin/build -G "Visual Studio 17 2022" -A x64
cmake --build plugin/build --config Release --target LayerAlign_VST3 engine_test host_test update_test
python plugin/test/check.py
```

The audio engine (`Engine.h`, `Tuner.h`, `Evener.h`) does not use JUCE. See [CONTRIBUTING](CONTRIBUTING.md) and [SECURITY](SECURITY.md).

## License
[AGPL-3.0](LICENSE). Uses [JUCE](https://juce.com) under AGPL-3.0. VST is a trademark of Steinberg Media Technologies GmbH.
