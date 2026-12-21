# Cluster mock-ups

Bezel pictures for the app's Live tab: pick a cluster, drop a gauge page, a readout or a lamp into each hole, and
see the screens as they would sit in the car. The app downloads the ones you pick (Live > Cluster) and can delete
them again; nothing here is built into the firmware.

Each cluster is a folder named by its id, listed in `index.json`:

- `cluster.png`: the bezel, about 1600 px wide, with the gauge holes and the outside see-through (alpha 0).
- `cluster.json`: `name`, `width`, `height` (of the png) and `holes`: each with an `id`, a `kind` (`gauge` = round,
  takes a screen page; `readout` = square, takes a number; `lamp` = small, takes a warning lamp), a `shape`
  (`round` with `x`, `y`, `r`, or `square` with `x`, `y` = centre, `w`, `h`), in png pixels.

To add one in the app: Live > Cluster > **Add cluster**, pick the picture (PNG or JPG) and a name. See-through
openings are found by themselves (round or big ones = gauge, smaller squares = readout, small = lamp, screw holes
skipped); a picture without them gets its openings cut with the magic wand. Click a found hole to change its kind.
**Share** saves it in Documents\MSP-DASH clusters as kept here, to send in. To add one here: a picture you took or
one with a free licence, holes cut see-through, sent as a pull request. The
app's "Edit holes" mode fixes a hole's place or size and keeps that on your PC.
