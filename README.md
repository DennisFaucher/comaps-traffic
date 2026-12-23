# CoMaps Traffic

This is a fork of [CoMaps](https://codeberg.org/comaps/comaps), an offline-first maps app. This fork adds TomTom live traffic to the Android app.

<img width="1080" height="2400" alt="Screenshot_20261223-114137" src="https://github.com/user-attachments/assets/83c1c831-6432-48e3-ba63-65a6011c0c8a" />


## Changes

- Shows TomTom traffic speeds and road closures on the map.
- Supplies traffic information to routing.
- Lets each user enter their own TomTom API key. The key is stored securely on the device.

## Build the Android app

Install Android Studio, the Android SDK, and Python 3. See [CoMaps Android setup](docs/INSTALL.md#android-app) for SDK requirements and configuration. Allow about 30 GB of free disk space.

From the repository root, initialize dependencies and generate build files:

```bash
git submodule update --init --recursive --depth 1
./configure.sh -m
```

Then build the F-Droid debug variant:

```bash
cd android
./gradlew assembleFdroidDebug
```

You can also open the `android/` directory in Android Studio and select the `fdroidDebug` build variant.

## Add a TomTom API key

Get an API key from the [TomTom Developer Portal](https://developer.tomtom.com/). In the app, open **Settings → TomTom API key** and enter it. You can also select the Traffic layer; the app will ask for a key if one is not set.

Each user should enter their own key in the app. Do not put API keys in source files or commit them to the repository.

## License

Apache-2.0. See [LICENSE](LICENSE).
