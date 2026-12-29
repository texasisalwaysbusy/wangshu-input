# Compact voice review layout

Run `python3 run.py PROJECT NEW_OUTPUT_DIRECTORY` with Python 3.10+ and JDK 17+
on the path. PROJECT is the repository root. Use a new output directory outside
the source tree. The runner writes generated Java, classes, source hashes and
small logs there. No microphone, editor, settings, clipboard, model, network,
device, Android SDK or app installation is involved.

The runner compiles the production viewport against minimal vertical view
geometry and extracts the service's viewport construction, sizing and current
review mounting branch. It also runs the existing seven height budget cases.
The simulated keyboards use an explicit toolbar or candidate height, a
single-line status height and four rows. The 46,656 configurations vary
orientation, API-level inset rules, density, window size, navigation height,
parent height, header, starting scroll and return from the separate voice
layer. This is a stress matrix, not a frequency estimate for phone users.

On compact layouts the actions should be visible with as much of the transcript
as fits, without increasing the window budget or shrinking controls. If the
parent is shorter than the row, only the available part can be shown. Check
the bottom keys, regular portrait, same-draft rebuilds, dismissal, stale or
hidden panels, manually changed scroll and a reopened draft separately.

An additional 84 checks inject a limited set of visibility transitions,
manual movements and one-shot reentrant callbacks during layout. Another
52 scenarios restore visibility via notifications without a second layout
and check that no synthetic global listener is retained. These injected
callbacks test defensive behavior. They do not establish that the service
has such listeners or that an Android host delivers these events in this
order.

The JVM checks do not measure Android fonts, dispatch touches, exercise focus
or observe an actual application's text area. `LandscapeViewportChecks` also
covers the review with native Android views when separately run on an
authorized test device. Verify reachability, scrolling and body visibility
in an approved synthetic editor before claiming device acceptance.
