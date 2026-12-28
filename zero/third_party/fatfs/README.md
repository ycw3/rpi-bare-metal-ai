# FatFs R0.16

By ChaN, http://elm-chan.org/fsw/ff/. The license is in `LICENSE.txt`.

All files are unchanged except for `ffconf.h`, the configuration. These settings
differ from the original:

| Setting | Value | Why |
|---|---|---|
| `FF_USE_MKFS` | 1 in `tools/make_card.c` only | The kernel never formats a card |
| `FF_CODE_PAGE` | 437 | US |
| `FF_USE_LFN` | 1 | Long file names |
| `FF_LFN_UNICODE` | 2 | File names are UTF-8 |
| `FF_FS_NORTC` | 1 | There is no clock that knows the date |
| `FF_FS_LOCK` | 16 | Refuses to delete a file that is open, which would damage the card |
