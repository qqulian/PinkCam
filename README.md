# PinkCam

Самодостаточная связка «Android-камера → Windows виртуальная камера» без OBS,
без ручных `.bat`-скриптов и без лишних внешних рантаймов (ffmpeg-cli,
VB-Cable и т.п. не требуются).

```
PinkCam/
├── android/        # нативное Android-приложение (Kotlin, CameraX, MediaCodec)
├── windows/         # нативное Windows-приложение + DirectShow-фильтр виртуальной камеры (C++)
├── docs/            # архитектура и протокол
└── .github/workflows/ # сборка APK и portable-zip через GitHub Actions
```

## Важно: статус сборки в этой среде

Я собрал полный исходный скелет обеих частей, протокол, фильтр виртуальной
камеры и CI-пайплайны. Но в этой песочнице нет Android SDK/NDK и нет MSVC —
скомпилировать итоговые `.apk`/`.exe` здесь невозможно физически. Готовые
бинарники появятся сами после первого `git push` — это и есть смысл CI
(`.github/workflows/*.yml`): вы просто заливаете код в свой GitHub-репозиторий,
Actions всё соберёт и положит portable-zip и APK в Releases. Собирать руками
локально тоже можно (Android Studio / Visual Studio), но вручную запускать
`.bat` не нужно нигде — регистрация камеры делается кнопкой в GUI (см. ниже).

## Как это работает

1. **Android** снимает видео через CameraX, кодирует в H.264 аппаратным
   `MediaCodec`, отдельно считает alpha-маску человека (MediaPipe Selfie
   Segmentation) для режимов блюра и шлёт два потока по UDP + лёгкий
   control-канал по TCP (JSON, see `docs/PROTOCOL.md`).
2. **Windows app** принимает оба потока, декодирует через Media Foundation
   (аппаратно), применяет зум/пан/цветокоррекцию/блюр и кладёт готовый кадр в
   **shared memory** (`PinkCam_SharedState`), откуда его забирает...
3. **PinkCamFilter.dll** — DirectShow source filter, который видят Zoom /
   Teams / Discord / OBS как обычную веб-камеру «PinkCam». Он не делает
   декодирование сам — просто читает готовый RGB-кадр и состояние
   `idle/streaming` из той же shared memory и отдаёт его наружу. Пока
   телефон не подключился — фильтр отдаёт статичную заглушку (idle).
4. Регистрация/удаление фильтра из системы — две кнопки в GUI
   (`Зарегистрировать камеру` / `Удалить камеру`), они вызывают
   `DllRegisterServer`/`DllUnregisterServer` из `PinkCamFilter.dll` напрямую
   через `LoadLibrary`/`GetProcAddress` с запросом прав администратора через
   манифест (UAC), без `regsvr32.exe` и без `.bat`.

## Сборка

### Android
```
cd android
./gradlew assembleRelease
```
APK: `android/app/build/outputs/apk/release/app-release.apk`

APK всегда подписан, и его можно установить на телефон. По умолчанию
используется отладочный ключ; в GitHub Actions он новый при каждой сборке,
поэтому перед установкой следующей версии старую придётся удалить. Чтобы версии
обновлялись поверх друг друга, создайте постоянный ключ (команда спросит пароль):
```
keytool -genkeypair -keystore pinkcam.keystore -storetype PKCS12 -alias pinkcam -keyalg RSA -keysize 4096 -validity 10000
```
и добавьте в Settings → Secrets and variables → Actions:
- `ANDROID_KEYSTORE_BASE64` — файл `pinkcam.keystore` в base64;
- `ANDROID_KEYSTORE_PASSWORD` — пароль от него;
- `ANDROID_KEY_ALIAS` — `pinkcam`.

Файл ключа не коммитьте и сохраните копию: без него обновить уже установленное
приложение нельзя.

### Windows (portable)
```
cmake -S windows -B build -A x64
cmake --build build --config Release
cmake --install build --config Release --prefix build/portable
```
Результат — папка `build/portable/PinkCam` с `PinkCam.exe` и
`PinkCamFilter.dll` рядом: это и есть portable-версия, архивируется в zip,
распаковал — запустил, ничего в систему заранее не ставится до нажатия
«Зарегистрировать камеру».

### CI
`.github/workflows/release.yml` по тегу `v*` собирает обе части и прикладывает
`PinkCam-android.apk` и `PinkCam-windows-portable.zip` к GitHub Release.

## Что сделано полностью / что обозначено заглушкой

- Протокол, транспорт, структура состояния, зум/пан с ограничениями, режимы
  фокуса, DirectShow-регистрация, shared-memory мост, пайплайн CI — реализованы.
- Модель сегментации (MediaPipe `selfie_segmenter.tflite`) не включена
  бинарно (весит мегабайты и качается отдельно) — `CameraController.kt`
  содержит точку подключения, в `docs/ARCHITECTURE.md` расписано, как её
  добавить.
- Аппаратный H.264 энкодер/декодер настроен на профиль Baseline/Main 1280x720
  как безопасный дефолт — профили и битрейт вынесены в константы, их стоит
  подстроить под конкретные телефон/ПК при первом реальном тесте.
