# Image orientation

The strip is 32 APA102 LEDs. `DEFAULT_SACRIFICIAL_LEDS` is 0. LED 0 is the bottom of the picture. LED 31 is the top. Columns play left to right.

## What to send

Leave the picture upright. The top of the file is the top of the image.

- A PNG or raw RGB upload is flipped once in `scalePovImageRow` (`POST /api/image`), so the bottom row is stored at index 0 and shown on LED 0.
- A `.pov` file from `image_converter.py` / `pov_sd_converter.py` is POV1: 20-byte header, row-major, top row first. The Teensy reverses those rows when it loads the file.
- A file the Teensy saved itself is a 4-byte header and column-major pixels already in display order. Loading it does not flip again.
- The on-device **Flip Vertical** checkbox, and `flip_vertical` in the Python tools, are extra flips. Leave them off.

Built-in demo images are drawn straight into the display buffer. They are not passed through the upload scaler.

## Hardware check

Draw the word TOP at the top of an image and upload it with Flip Vertical unchecked.

- LED 31 shows TOP
- LED 0 shows the bottom of the image

```bash
cd examples
python3 create_demo_image.py my_test.png
python3 image_converter.py my_test.png my_test_pov.png
```

`my_test_pov.png` still has TOP at the top of the file. Upload that file. The poi places TOP on LED 31.

## Where this used to disagree

An earlier note said every converter should flip vertically and that the strip was 31 display LEDs with LED 0 sacrificial. That flip, applied on top of the firmware flip, turns the picture upside down. The converters no longer do it. See [POV_DISPLAY_ORIENTATION_GUIDE.md](../docs/POV_DISPLAY_ORIENTATION_GUIDE.md) and [IMAGE_CONVERSION.md](../docs/IMAGE_CONVERSION.md).
