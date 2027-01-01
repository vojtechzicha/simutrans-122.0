# Pictures at double size, for zooming in (fork feature, no save change)

The owner (1 January 2027), after a trial RegioFox rendered from a 3D model: "implement/commit/install the crisp fix". The game has
one picture of every object and direction, drawn for normal zoom; zoomed in it was only enlarged. Now an image may bring the same
picture at double size, and the game shows that one while zoomed in (2/1, 3/2 and 4/3). At normal zoom and zoomed out everything is
drawn from the normal picture as before, so the detail doesn't show there.

- **Making one**: put `NAME@2x.png` beside `NAME.png`, exactly twice as wide and high, with the same cells. The dat stays as it is:
  offsets are those of the normal picture. makeobj (`image_writer_t::write_double`) adds it to every image cut from `NAME.png`,
  except those marked not zoomable (`> `). Player colours, lamps, lit windows and half-transparent pixels work as in the normal one.
- **In the pak**: a child node `IM2X` of the `IMG` node, with the data of an image of version 3 in pixels of the double size. The stock
  game and older builds of the fork skip it with a warning ("skipping unknown IM2X-node") and show the normal picture, so such a pak may
  be installed before every PC has the new program.
- **In the game**: `image_reader_t::register_obj` hands it to `register_image_double` (`display/simgraph16.cc`). `rezoom_img` takes it
  when the zoom is above 1/1: as it is at 2/1, by area average (`scale_double`) at 3/2 and 4/3. Base size, offsets for windows, depot
  pictures and the Build window use the normal picture.
- **The closest zoom, 3/1** (1 January 2027; the owner: "could we support one more zoom level"): one step past 2/1, a pak128 tile is 384
  pixels wide. A picture at double size is enlarged one and a half times there, by `scale_double`, so it is a little softer than at 2/1;
  a normal one becomes 3x3 blocks with the corners of outlines rounded by the rule of 2/1 (`rezoom_img`, `zoomin_pixel`), which leaves no
  holes between tiles. It is zoom level 0 inside `simgraph16.cc`; `display_fit_img_to_width` (toolbar icons) starts at 2/1 as before.
  Panned over 200 places of Praha on the owner's save: about 1 ms a picture, some 110 MB more memory than at 2/1.
- **Memory**: four times the normal picture, once more while zoomed in. Meant for vehicles, not for ground.
- **Test**: scenario `double_picture` (harness command of that name): place, size and colours at all eleven zooms. Scenario `zoom_in` (`expect_nozoomgaps`):
  no holes between the tiles of hills from normal zoom to 3/1. The harness numbers the zooms 0 (2/1) to 9 (1/8), 3/1 is -1. `night N` sets how dark
  the pictures are, for `snap`.
