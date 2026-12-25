# Publishing on itch.io

The game's page is <https://axelei.itch.io/fjones> (`ITCH_GAME` is `axelei/fjones`).

The game can be on an itch.io page free of charge: the web build played on the
page, the other packages as downloads. Sending them is **off** until you turn it
on; nothing in the repository publishes anything by itself.

What is ready:

- `scripts/itch.py` makes the zip itch.io plays in the browser and sends every
  package to its channel.
- The CI job `itch` runs it on a tag, once the repository variable
  `ITCH_PUBLISH` is `true`.
- [`docs/itch/PAGE.md`](itch/PAGE.md) has the page's text and settings, and
  `docs/itch/cover.png` is the cover (630x500). Screenshots: `docs/images/shot*.png`.

## What you have to do

1. Make an account at [itch.io](https://itch.io).
2. **Create new project**, filled in from [`PAGE.md`](itch/PAGE.md). Save it as a
   **draft**: nobody else sees it.
3. Put a first version there, by hand or with CI (below).
4. Play it on the draft page, then set the project to **Public**.

## By hand

With the packages in `dist/` (`cmake -P scripts/package.cmake`), or those of a
GitHub release downloaded there:

```sh
python scripts/itch.py
```

makes `dist/itch/fjones-<version>-html5.zip`. Upload it on the project page and
tick **This file will be played in the browser**; upload the other packages
beside it.

## From CI

1. On itch.io, **Settings > API keys > Generate new API key**.
2. On GitHub, **Settings > Environments**, make an environment `itch` with
   yourself as **required reviewer**, so nothing is sent unapproved. In it, add
   the secret `BUTLER_API_KEY` with that key.
3. In **Settings > Secrets and variables > Actions > Variables**, add:
   - `ITCH_GAME`: the page, as `user/game` (from `https://user.itch.io/game`)
   - `ITCH_PUBLISH`: `true`
4. After the first push, on itch.io edit the project, tick **This file will be
   played in the browser** on the `html5` upload and save. It stays ticked for
   the later ones.

From then on, each tag asks for your approval and then updates every download
that was built. Set `ITCH_PUBLISH` to `false` to turn it off again.

## Trying it without sending anything

**Actions > CI > Run workflow** (or `gh workflow run ci.yml`) builds every
package and runs the `itch (dry run)` job: it needs no key, says what would be
sent where, and leaves the browser zip as the run's `itch-html5` artifact. A run
by hand never releases, publishes the web page or sends anything to a store.

## Worth knowing

- The browser keeps saves, settings and achievements; clearing the site's data
  loses them.
- Joining a game on a local network does not work from the page (the browser
  refuses it from an HTTPS site). Bots do.
- itch.io asks whether generative AI was used: see `PAGE.md`.
