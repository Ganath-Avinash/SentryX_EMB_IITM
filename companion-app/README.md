# SentryX companion app

The phone and web app for [SentryX](../README.md): live ride data over Bluetooth, crash countdown, emergency contacts, vehicle details and ride history.

React, TypeScript and Vite, packaged for Android with Capacitor. Setup is in the [main README](../README.md#run-it).

| Command | What it does |
|---|---|
| `npm run dev` | Start the app |
| `npm run build` | Type-check and build |
| `npm run lint` | Check the code |
| `npm run android:build` | Build and copy into the Android project |

`.npmrc` turns on `legacy-peer-deps`, because the Google sign-in plugin still asks for an older Capacitor version.
