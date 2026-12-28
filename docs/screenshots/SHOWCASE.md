# User showcase

The [Timeline user guide](https://myrqyry.github.io/timeline/) uses real, fresh
Linux OBS 32.2.0 captures. The hero uses the installed Colorway Osaka Jade
Perceptual theme and Bricolage Grotesque; detailed screenshots use stock OBS.
No personal scenes, stream credentials, or live outputs are used. Synthetic
scene artwork is generated only for the offline example; the visible OBS
and Timeline controls are actual native widgets. The screenshots are not
cross-platform runtime qualification.

For a fresh native OBS32 build (matching SDK, Xvfb, Bubblewrap, Python Pillow
and Qt Widgets/Test dev packages), from the repository root:

```sh
scripts/capture-showcase.sh /tmp/timeline-showcase-dark-new
TIMELINE_SHOWCASE_STOCK=1 scripts/capture-showcase.sh /tmp/timeline-showcase-stock-new
python3 scripts/promote-showcase.py /tmp/timeline-showcase-dark-new /tmp/timeline-showcase-stock-new
python3 scripts/verify-showcase.py
```

The dark capture requires the locally installed Colorway theme and Bricolage
font. The stock capture does not. Review screenshots visually before
promotion; the runner refuses failed native checks. The manifest pins the
actual module, source revision, probe, theme, OBS version and PNG hashes.
The browser test additionally checks every image and interaction under the
GitHub Pages subpath:

```sh
python -m pip install playwright
python -m playwright install chromium
python scripts/verify-showcase.py --browser
```

The Pages workflow validates on relevant changes; publication is a separate
explicit main-branch workflow dispatch with publish=true. It uploads only
the static site, not the capture logs, working OBS profile or module.
