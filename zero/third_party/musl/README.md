# musl 1.2.6

By Rich Felker and others, https://musl.libc.org/. The license is in `COPYRIGHT` inside
the archive (MIT, for the most part).

`musl-1.2.6.tar.gz` is the original release, unchanged. The build unpacks and compiles it in
`build/`. The other file is its signature, from the key with the fingerprint
`8364 8929 0BB6 B70F 99FF DA05 56BC DB59 3020 450F`. To check it, get the key from
https://musl.libc.org/musl.pub and run

```bash
gpg --verify musl-1.2.6.tar.gz.asc musl-1.2.6.tar.gz
```
