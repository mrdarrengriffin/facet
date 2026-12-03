# Contributing to Facet

Thanks for wanting to help. Facet is early and small, so every bit of help counts, and you don't need to write code
to make a difference. Pick whatever suits you:

| I want to... | Start here |
|---|---|
| Tell you something is broken | [Report a bug](#report-a-bug) |
| Plan a change | [Write a good issue](#write-a-good-issue) |
| Try Facet on my panel | [Test on a device](#test-on-a-device) |
| Fix a typo or explain something better | [Improve the docs](#improve-the-docs) |
| Write code | [Contribute code](#contribute-code) |
| Suggest a screen, a component or a better way | [Share an idea](#share-an-idea) |

Not sure where something fits? Open an issue and ask. There are no silly questions.

## Report a bug

[Open a bug report](https://github.com/mrdarrengriffin/facet/issues/new?template=bug.yml). The most useful reports say:

- what you did, what you expected, and what happened instead;
- where: which panel (or the docs site, and which browser);
- the firmware version, if it happened on a panel (Home Assistant shows it on the panel's device page);
- a photo or screenshot, if it is something you can see;
- the panel's problem report: on the panel, Settings > About > Report a problem shows the address of its report
  page, such as `http://192.168.1.50/fw/report`. Open it on a computer on the same Wi-Fi and follow the steps at the
  top: copy or download the report, open a new issue on GitHub, and paste it into the Report box. It keeps the logs
  from before a restart, Wi-Fi and Home Assistant drops and the last crash, with tokens, keys and passwords removed.

## Test on a device

Real panels find things the browser never will, so test reports are gold.

**Panels:** the [Waveshare ESP32-P4-86](https://mrdarrengriffin.github.io/facet/install/) (4", 720 x 720) and the
Guition ESP32-S3-4848S040 (4", 480 x 480). Other panels are planned; if you have one, an issue saying so helps us
decide what comes next.

**Install the latest release** (or a Beta) from your browser on the [Install](https://mrdarrengriffin.github.io/facet/install/)
page (Chrome or Edge, USB-C data cable). It replaces what is on the panel now. Updates then arrive in Home Assistant.

**What to try:** go round every screen, tap, swipe and long press, switch dark and light, and leave it running for a
day. Things worth noticing: anything that looks off (clipped text, misaligned edges, wrong colours), anything slow or
janky, controls that don't do what they say, and anything that reboots or freezes.

**Report it** with the [device test report](https://github.com/mrdarrengriffin/facet/issues/new?template=device-test.yml):
panel model, firmware version, what worked, what broke. "Everything worked" is a useful report too.

## Improve the docs

Every page on the [docs site](https://mrdarrengriffin.github.io/facet/) has an **Edit this page on GitHub** link at the
bottom. It opens the file that holds that page's text: edit it in the browser and GitHub turns it into a pull request
for you. Spotted something but don't want to edit? Use **Report a problem** next to it, or
[open a docs fix](https://github.com/mrdarrengriffin/facet/issues/new?template=docs.yml).

Some pages are generated: a component's description comes from the comment at the top of its `.cpp` file, a screen's
from its spec in `renderer/specs/`. The edit link takes you to the right file either way.

## Contribute code

### How the repository fits together

| Folder | What |
|---|---|
| `renderer/` | the C++/LVGL renderer: core, foundations, components, screens, specs, tokens and the tools that check them ([renderer/README.md](renderer/README.md)) |
| `firmware/` | the ESPHome external component and the bundler that packs the renderer into it |
| `site/` | the docs site (Astro), generated from what the renderer registers |

### Work on the docs site

The site is built around the docs flavour of the WASM renderer, so it needs the renderer setup below (a text-only fix
needs nothing: use the page's **Edit this page on GitHub** link).

```sh
FW_FEATURES=docs renderer/build.sh  # the docs flavour of the WASM build
cd site && npm ci
npm run dev                         # or: npm run build
```

### Building & testing

Everything goes through one command at the repo root, `./facet` (`./facet help` lists it). It needs Node 24,
Python 3 and [emsdk](https://emscripten.org) (LVGL, the fonts and `lv_conf.h` are in the repo); a firmware build also
needs [ESPHome](https://esphome.io). The first run does `npm ci` for you.

| Command | What it does | When | Time |
|---|---|---|---|
| `./facet build wasm [1x\|1.5x]` | the renderer as WebAssembly (1.5x = the 720 panel, 1x = the 480 panel; both by default) | while you work | ~35 s a density |
| `./facet build firmware <board>` | a panel's firmware (`waveshare-p4-86`, `waveshare-p4-86-v3` for chip v3.x, `guition-4848s040`): the factory and OTA images | to try a change on a panel | ~3 min, seconds when nothing changed |
| `./facet check quick [--ids a,b]` | build 1.5x, then the quick checks (tokens, contrast, contract, host tests, the rules) and the functional tests of the components or screens you name | before every commit | ~10 s with `--ids`, ~3.5 min without |
| `./facet check full` | both builds, then every check at both densities: every rule (grid, clipping, contrast, visual, behaviour), every functional test, the image decoders, the editor's browser tests | CI on every push and pull request; before a release | ~10 min |
| `./facet check nightly` | full, then the slow ones: memory errors (ASan), theme fuzzing, frame times, the bench, the virtual panel (the firmware run on Linux) | overnight | ~30 min |

Each step prints one PASS / FAIL line with its time; a failure shows its error lines and the log file. Add
`--no-build` to check the build that is already there. While you work, `node renderer/watch.mjs` rebuilds on save.
Where builds and caches go can be set in `local.env` at the repo root ([renderer/README.md, "Paths"](renderer/README.md#paths-localenv-untracked)).

The house rules, in short: every value comes from a token, sizes sit on the 4 px grid, everything works at 720 and
480 in dark and light, and screens are made of real components (a new arrangement is a new layout component). The
checks hold them; the [renderer README](renderer/README.md) has the detail. If the build setup gets in your way, open
an issue: getting a second person building Facet is worth fixing.

### Adding a data source (adapter)

A screen's data can come from a public API (no account or key, read by the panel itself) or a Home Assistant
integration. Each source is an **adapter** onto the screen's one model ([CONTRACT.md](renderer/CONTRACT.md) C51,
C51b): a row in `renderer/sources/sources.json`, the source in the screen's spec (`renderer/specs/<screen>.json`), a
branch in the feed's `renderer/core/<feed>_source.cpp` that maps the source onto the model, and a functional test on
the fake Home Assistant or fake web. No screen changes. The steps, a worked example, each screen's model and the pull
request checklist: [Writing an adapter](https://mrdarrengriffin.github.io/facet/inside/adapters/).

### Pull requests

1. Fork, then branch from `main`.
2. Keep each pull request to one thing: one fix, one component, one page.
3. Say what changed and why; for anything visible, add a screenshot at 720 and 480.
4. Commit messages: a short summary line, `Area: what changed` (for example `Docs: contributing page` or
   `Toggle: thumb follows the drag`), then more detail below if it helps.

Small pull requests get reviewed fastest. For anything big, open an issue first so we can agree the shape before
you spend the time.

Open work lives on the [project board](https://github.com/users/mrdarrengriffin/projects/3); a `facet-NNN` in a
comment or commit is an item there. How a release is cut: [RELEASING.md](RELEASING.md).

## Write a good issue

Issues are public and are how the work is planned: every one is on the [project board](https://github.com/users/mrdarrengriffin/projects/3).
A good one can be picked up by someone who has never seen the conversation that led to it:

- **Title:** the area, then the change: `Media: list every speaker on the screen`, not `media bug`.
- **Problem:** what is wrong or missing today, for whom. Link the screen, component or file.
- **Proposal:** the change, and what it touches (a spec, the contract, the docs).
- **Done when:** checkable outcomes, so everyone agrees when it is finished.

Use the [bug report](https://github.com/mrdarrengriffin/facet/issues/new?template=bug.yml) for something broken and
[planned work](https://github.com/mrdarrengriffin/facet/issues/new?template=task.yml) for the rest. Commits that finish
one say `Fixes #N`.

## Share an idea

New screens, components, panels, sounds, better words: start a thread in [Discussions > Ideas](https://github.com/mrdarrengriffin/facet/discussions/categories/ideas).
The [roadmap](https://mrdarrengriffin.github.io/facet/roadmap/) shows what is available, in progress and planned.

## Be kind

Everyone taking part agrees to the [Code of Conduct](CODE_OF_CONDUCT.md). By contributing you agree your work is
released under the project's [MIT licence](README.md#licence).
