# Troubleshooting Flowchart

## Upside-Down Images
1. Leave Flip Vertical unchecked, and leave the Python `flip_vertical` option off. Those are extra flips.
2. The file itself stays upright (top row first). Firmware puts that top row on LED 31.
3. Upload an image with TOP at the top. LED 31 should show it.
4. A second flip in a converter plus the firmware flip is what turns the picture over.

## Incorrect Colors
1. Verify color settings in device configuration.
2. Check if the source file has correct color profiles.
3. Update display drivers or software if needed.
4. Test with a different image file.

## LED 0 Showing Data
1. Confirm that LED connections are secure.
2. Check for software updates that address display issues.
3. Restart the device to reset the LED settings.
4. Execute diagnostic mode to analyze LED functionality.

## Squeezed/Stretched Images
1. Verify the aspect ratio settings of the display device.
2. Check if the source image matches the display resolution.
3. Adjust the scaling options in the device settings.
4. Test with various images to ensure consistency.

## Verification Procedures for Static Displays
1. Power on the device and check initial display status.
2. Run a series of diagnostic tests provided in the menu.
3. Compare output with expected results; document any discrepancies.

## Verification Procedures for Spinning Displays
1. Confirm that the spinning mechanism is engaging properly.
2. Run a rotation test to observe image stability.
3. Check for any mechanical obstructions. 
4. Assess the display in both static and dynamic modes to ensure accuracy.

---

This document aims to assist users in diagnosing and resolving common issues encountered with the display system. For further assistance, refer to the user manual or contact support.