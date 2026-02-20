# Font Assets for Production

## Required Fonts
Place the following font files in this directory before building:

- **Roboto-Regular.ttf** (Required)
- **Roboto-Bold.ttf** (Required)

## Download Instructions

### Option 1: Google Fonts (Recommended)
Download from: https://fonts.google.com/specimen/Roboto

1. Click "Download family"
2. Extract the zip file
3. Copy these files to this directory:
   - `static/Roboto-Regular.ttf`
   - `static/Roboto-Bold.ttf`

### Option 2: Use System Font (Testing Only)
For development/testing, the native code will fallback to system fonts:
- Android: `/system/fonts/Roboto-Regular.ttf`
- iOS: `HelveticaNeue`

**Warning**: System font fallback should NOT be used in production as some OEMs remove these fonts.

## License
Roboto is licensed under Apache License 2.0
https://github.com/google/roboto/blob/main/LICENSE

## Integration with Native Code
Once fonts are added here, update `renderer.cpp` line 258:
```cpp
const char* fontPaths[] = {
    "assets/fonts/Roboto-Regular.ttf",  // Uncomment this line!
    "/system/fonts/Roboto-Regular.ttf",
    // ... rest of fallback paths
};
```

## Validation Checklist
- [ ] Downloaded Roboto fonts
- [ ] Placed in `assets/fonts/` directory
- [ ] Updated `renderer.cpp` to use bundled font
- [ ] Tested on device without system fonts (rare OEMs)
- [ ] Verified font loading in debug logs

## File Size
- Roboto-Regular.ttf: ~168 KB
- Roboto-Bold.ttf: ~167 KB
- Total: ~335 KB (acceptable for mobile app)
