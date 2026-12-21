# Changelog

## Unreleased

Tag albums: build albums from a tag file instead of folders, so one picture can
sit in several albums. Set `source=tags` under `[albums]` and describe the
albums as rules (`all`, `any`, `none`) in `wallfold-tags.json`; see the README.
Folder albums remain the default, and a missing or broken tag file falls back to
them with a warning.

Album covers prefer pictures that earlier covers haven't used, so albums that
share pictures mostly get different covers. A picture is reused when an album
runs out of new ones, and a broken image is replaced when another readable
picture is available.

## 0.2.0

Slideshow: change the wallpaper on a timer, from the picker (F5) or
`wallfold slideshow on 30m`. F6 shows an album's pictures shuffled instead of
by name.

Prebuilt downloads: a Linux AppImage (x86_64) and a macOS app (Apple Silicon
and Intel).

## 0.1.0

First release. Browse albums in eight layouts, preview a wallpaper full screen,
and set it or shuffle the album. Includes a command-line rotator, automatic
covers and an optional offscreen recorder.
