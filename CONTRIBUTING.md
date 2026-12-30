# Contributing

Reports from other devices are the most useful thing right now: this has been
played on one Fire TV Stick with one PS5.

**When reporting a problem**, say which device and system version, whether the
PS5 is wired or on Wi-Fi, and add the log if you can. On the Fire TV that's
`TV=TV_ADDRESS:5555 tools/tv.sh log`; the desktop client prints it.

**Never post** `console.json`, `account.json`, or a package made while
`tools/setup_tv.py` was running. They hold the keys to your console. Logs don't.

**Code.** `core/` must stay free of any platform's own interfaces; those go in
`native/` (Vega), `desktop/` or `android/`. Run the tests before sending a
change, with `-DRP_SANITIZE=ON`. Anything that reads from the network needs a
test that feeds it damaged data. To see how something holds up when packets go
missing, use `DROP=12 tools/capture.py 10 out.h265 hevc 1080 60`.

**Translations** are in `translations/`, one file for each language, with the English text as the key.
After changing one, run `tools/translate.py`: it makes the files for every platform. Only English and Japanese
have been read by somebody who speaks the language, so corrections are very welcome.

By contributing you agree that your work is licensed under AGPL-3.0.
