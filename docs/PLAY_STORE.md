# Enabling the push to Google Play

What has to be done by hand before a release tag sends the game to Google Play. The CI job (`play` in
`.github/workflows/ci.yml`) and the `google-play` environment, with placeholders, already exist. Until
`PLAY_PUBLISH` is `true` the job is skipped.

## 1. Upload key

- [ ] Make it (once), outside the repository, and keep a copy of the file and its password somewhere safe:

  ```sh
  keytool -genkeypair -keystore ~/fjones-upload.jks -alias upload -keyalg RSA -keysize 2048 -validity 10000
  ```

## 2. Play Console

- [ ] Open a developer account (US$25, once; identity and device checks).
- [ ] Create the app (`com.github.axelei.fjones`), as a game, free.
- [ ] Fill in the store page (icon, feature graphic, screenshots, description) and the forms (privacy
      policy link, data safety, content rating, target audience).
- [ ] Build the first bundle and upload it by hand to the internal testing track (the upload API needs the
      app to have one). In Git Bash or a Linux shell, with `FJ_VERSION` set to the release:

  ```sh
  export FJ_KEYSTORE=~/fjones-upload.jks FJ_KEY_ALIAS=upload
  read -rs FJ_KEYSTORE_PASS && export FJ_KEYSTORE_PASS
  FJ_VERSION=X.Y.Z python3 scripts/build-android.py --aab   # the release's version
  ```

## 3. Service account (lets GitHub upload)

- [ ] In Google Cloud, turn on the *Google Play Android Developer API*.
- [ ] Make a service account and download a JSON key for it.
- [ ] In the Play Console, invite the service account's address, with permission to release this app only.

## 4. GitHub

From the repository's folder, in your own terminal:

- [ ] `base64 -w0 ~/fjones-upload.jks | gh secret set ANDROID_KEYSTORE_BASE64 --env google-play`
- [ ] `gh secret set ANDROID_KEYSTORE_PASS --env google-play` (it asks for it)
- [ ] `gh secret set PLAY_SERVICE_ACCOUNT_JSON --env google-play < service-account.json`
- [ ] `gh variable set PLAY_PUBLISH --body true` (last)

The key file and the JSON never go in the repository: it is public. The variables `ANDROID_KEY_ALIAS`
(`upload`) and `PLAY_STATUS` (`draft`) are set already; change `PLAY_STATUS` to `completed` once the app
has been published.

## 5. Each release

- [ ] Raise the version in `CMakeLists.txt`: Play refuses a version code it has seen.
- [ ] Push the tag, and approve the `play` job when GitHub asks.
- [ ] In the Play Console, promote the build from internal testing.

## Before it can be public

A personal account needs a closed test with 12 testers opted in for 14 days in a row before it can apply
for production.
