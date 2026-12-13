#!/usr/bin/env python3
"""
POV Image Converter
Converts regular images to POV-compatible format.

IMPORTANT: The LED strip forms the VERTICAL axis of the display.
- HEIGHT defaults to 32 pixels (one row per LED, sacrificial count 0)
- WIDTH scales with the same factor. Past max width, height shrinks too
- Output files stay upright: the top of the picture is the first row
- Web upload and a POV1 SD load each flip once, so LED 0 shows the bottom
  row and LED 31 shows the top row
- Columns play left to right
- flip_vertical is an extra flip. Leave it off for a correct picture
"""

try:
    from PIL import Image, ImageEnhance
except ImportError:
    print("This script requires Pillow (PIL)")
    print("Install with: pip install Pillow")
    exit(1)

import sys
import os
import struct

# POV1 header the Teensy reads. struct.pack('<IIHHII', ...) is 20 bytes.
# Magic is little-endian 0x504F5631 (bytes 31 56 4F 50). Pixel bytes are
# row-major, top row first. The Teensy reverses rows on load.
POV_MAGIC = 0x504F5631  # "POV1" in hex
POV_VERSION = 1
POV1_HEADER_BYTES = 20
SD_MAX_DIMENSION = 1024  # CLI ceiling. The Teensy array is 400 by 32.

# One row per display LED. Sacrificial count default is 0, so the strip is 32.
POV_HEIGHT = 32
POV_MAX_WIDTH = 400

def fit_pov_size(src_width, src_height, height=POV_HEIGHT, max_width=POV_MAX_WIDTH):
    """Match fitPovImageSize: half-up width, and shrink height when the cap binds."""
    if src_width <= 0 or src_height <= 0 or height <= 0 or max_width <= 0:
        return 0, 0
    width = (height * src_width + src_height // 2) // src_height
    if width < 1:
        width = 1
    fitted_height = height
    if width > max_width:
        uncapped = width
        width = max_width
        fitted_height = (height * max_width + uncapped // 2) // uncapped
        if fitted_height < 1:
            fitted_height = 1
        if fitted_height > height:
            fitted_height = height
    return width, fitted_height

def convert_image_for_pov(input_path, output_path=None, height=POV_HEIGHT, max_width=200,
                         enhance_contrast=True, flip_horizontal=False):
    """
    Convert an image to an upright PNG for web upload.

    Height defaults to 32. Width keeps the aspect ratio. When width would
    pass max_width, height shrinks by the same factor. The PNG is not
    flipped: POST /api/image puts the bottom row on LED 0.
    """
    
    if not os.path.exists(input_path):
        print(f"Error: Input file not found: {input_path}")
        return False
    
    try:
        # Load image
        print(f"Loading image: {input_path}")
        img = Image.open(input_path)
        print(f"Original size: {img.width}x{img.height}")
        
        # Convert to RGB if necessary
        if img.mode != 'RGB':
            print(f"Converting from {img.mode} to RGB")
            img = img.convert('RGB')
        
        new_width, new_height = fit_pov_size(img.width, img.height, height, max_width)
        if new_width < 1 or new_height < 1:
            print("Error: image has no pixels")
            return False
        if new_width == max_width and new_height != height:
            print(f"Width capped at {max_width}; height scaled to {new_height}")

        print(f"Resizing to {new_width}x{new_height}")
        img = img.resize((new_width, new_height), Image.NEAREST)

        if flip_horizontal:
            print("Flipping image horizontally")
            img = img.transpose(Image.FLIP_LEFT_RIGHT)

        # Leave the PNG upright. The upload scaler flips once.
        
        # Enhance contrast if requested
        if enhance_contrast:
            print("Enhancing contrast")
            enhancer = ImageEnhance.Contrast(img)
            img = enhancer.enhance(2.0)
        
        # Generate output path if not provided
        if output_path is None:
            base, ext = os.path.splitext(input_path)
            output_path = f"{base}_pov.png"
        
        # Save as PNG
        print(f"Saving to: {output_path}")
        img.save(output_path, 'PNG')
        
        print("Conversion successful!")
        print(f"Final size: {img.width}x{img.height}")
        return True
        
    except Exception as e:
        print(f"Error during conversion: {e}")
        return False


def convert_image_to_pov_data(input_path, height=POV_HEIGHT, max_width=POV_MAX_WIDTH,
                              enhance_contrast=True, flip_horizontal=False, flip_vertical=False):
    """
    Convert an image to POV RGB bytes (width, height, bytes) or None.

    Bytes are row-major, top row first, unless flip_vertical is set.
    flip_vertical is an extra flip: the Teensy already reverses POV1 rows
    so an unflipped file shows LED 31 as the top of the picture.
    """
    if not os.path.exists(input_path):
        return None
    try:
        img = Image.open(input_path)
        if img.mode != 'RGB':
            img = img.convert('RGB')
        new_width, new_height = fit_pov_size(img.width, img.height, height, max_width)
        if new_width < 1 or new_height < 1:
            return None
        img = img.resize((new_width, new_height), Image.NEAREST)
        if flip_horizontal:
            img = img.transpose(Image.FLIP_LEFT_RIGHT)
        if flip_vertical:
            img = img.transpose(Image.FLIP_TOP_BOTTOM)
        if enhance_contrast:
            enhancer = ImageEnhance.Contrast(img)
            img = enhancer.enhance(2.0)
        return (img.width, img.height, img.tobytes())
    except Exception:
        return None


def save_as_pov(input_path, output_path=None, height=POV_HEIGHT, max_width=POV_MAX_WIDTH,
                enhance_contrast=True, flip_horizontal=False, flip_vertical=False):
    """
    Convert an image to .pov format for direct SD card upload.
    Output format matches Teensy SD storage (header + RGB data).
    """
    result = convert_image_to_pov_data(
        input_path, height=height, max_width=max_width,
        enhance_contrast=enhance_contrast, flip_horizontal=flip_horizontal,
        flip_vertical=flip_vertical
    )
    if result is None:
        return False
    width, height, rgb_data = result
    if output_path is None:
        base, _ = os.path.splitext(input_path)
        output_path = f"{base}.pov"
    if not output_path.lower().endswith('.pov'):
        output_path += '.pov'
    try:
        data_size = width * height * 3
        header = struct.pack('<IIHHII',
            POV_MAGIC, POV_VERSION, width, height, data_size, 0)
        if len(header) != POV1_HEADER_BYTES:
            print(f"Error: POV1 header is {len(header)} bytes, expected {POV1_HEADER_BYTES}")
            return False
        with open(output_path, 'wb') as f:
            f.write(header)
            f.write(rgb_data)
        print(f"Saved .pov file: {output_path} ({width}x{height})")
        print("Row 0 is the top of the picture. Copy it to /poi_images on the SD card.")
        return True
    except Exception as e:
        print(f"Error writing .pov file: {e}")
        return False


def print_usage():
    """Print usage information"""
    print("POV Image Converter")
    print("=" * 50)
    print()
    print("Usage:")
    print("  python image_converter.py <input_image> [output_file]")
    print("  python image_converter.py --pov <input_image> [output.pov]")
    print("  python image_converter.py --pov --batch <input_dir> <output_dir>")
    print()
    print("Options:")
    print("  --pov         Output .pov format for SD card (default: PNG for web upload)")
    print("  --batch       Batch convert all images in directory")
    print("  --height N    Target height in pixels (default: 32, one row per LED)")
    print("  --max-width N Max width in pixels (default: 400, max 1024 for .pov)")
    print()
    print("Examples:")
    print("  python image_converter.py photo.jpg")
    print("  python image_converter.py --pov photo.jpg")
    print("  python image_converter.py --pov photo.jpg images/heart.pov")
    print("  python image_converter.py --pov --batch ./photos ./sd_images")
    print()
    print("For .pov output: Copy files to SD card /poi_images/, then load via web UI.")
    print()
    print("GUI: Run pov_sd_converter.py for a visual interface.")

def main():
    """Main function"""
    args = sys.argv[1:]
    if not args or len(args) < 1:
        print_usage()
        sys.exit(1)

    pov_mode = '--pov' in args
    batch_mode = '--batch' in args
    for opt in ['--pov', '--batch']:
        if opt in args:
            args.remove(opt)

    height = POV_HEIGHT
    max_width = 400
    i = 0
    while i < len(args):
        if args[i] == '--height' and i + 1 < len(args):
            height = int(args[i + 1])
            args.pop(i)
            args.pop(i)
            continue
        if args[i] == '--max-width' and i + 1 < len(args):
            max_width = min(int(args[i + 1]), SD_MAX_DIMENSION)
            args.pop(i)
            args.pop(i)
            continue
        i += 1

    if batch_mode:
        if len(args) < 2:
            print("Batch mode requires: <input_dir> <output_dir>")
            sys.exit(1)
        input_dir, output_dir = args[0], args[1]
        if not os.path.isdir(input_dir):
            print(f"Error: Input directory not found: {input_dir}")
            sys.exit(1)
        os.makedirs(output_dir, exist_ok=True)
        exts = ('.jpg', '.jpeg', '.png', '.gif', '.bmp')
        count = 0
        for f in os.listdir(input_dir):
            if f.lower().endswith(exts):
                inp = os.path.join(input_dir, f)
                base = os.path.splitext(f)[0]
                out = os.path.join(output_dir, f"{base}.pov")
                if save_as_pov(inp, out, height=height, max_width=max_width):
                    count += 1
        print(f"\nConverted {count} images to {output_dir}")
        print("Copy the .pov files to your SD card /poi_images/ folder.")
        sys.exit(0 if count > 0 else 1)

    input_path = args[0]
    output_path = args[1] if len(args) > 1 else None

    if pov_mode:
        success = save_as_pov(input_path, output_path, height=height, max_width=max_width)
        if success:
            print("\nCopy this .pov file to your SD card /poi_images/ folder.")
            print("Then load it via the web interface (SD Card Storage section).")
    else:
        success = convert_image_for_pov(input_path, output_path, height=height, max_width=max_width)
        if success:
            print("\nYou can now upload this image via the web interface:")
            print("1. Connect to POV-POI-WiFi")
            print("2. Open http://192.168.4.1")
            print("3. Go to 'Upload Image' section")
            print("4. Select your converted image")
            print("5. Click 'Upload & Display'")

    sys.exit(0 if success else 1)


if __name__ == "__main__":
    main()
