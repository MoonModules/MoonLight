// Two 128x64 HUB75 panels chained and stacked into a 128x128 round wall, masking outside the circle with addGap() and separating panels with nextPanel().

class Stacked128RoundLayout {
  byte swapPanels = 0; // 1 = first panel on the wire is on the bottom
  byte flipTop = 0;    // 1 = top panel is mounted upside down (180 deg)
  byte flipBottom = 1; // 1 = bottom panel is mounted upside down (U-loop)
  byte mirrorX = 0;    // 1 = mirror whole wall left to right
  byte mirrorY = 0;    // 1 = mirror whole wall top to bottom

  int dimensions() { return 2; }

  string tags() { return "💫"; }

  void defineControls() {
    addControl("swapPanels", swapPanels, 0, 1); // first panel on wire on bottom
    addControl("flipTop", flipTop, 0, 1);       // top panel rotated 180 deg
    addControl("flipBottom", flipBottom, 0, 1); // bottom panel rotated 180 deg
    addControl("mirrorX", mirrorX, 0, 1);       // mirror wall left to right
    addControl("mirrorY", mirrorY, 0, 1);       // mirror wall top to bottom
  }

  void placeLights() {
    for (int p = 0; p < 2; p = p + 1) {
      int isTop = 0;
      if (p == swapPanels) { isTop = 1; }
      int flip = flipBottom;
      int baseY = 64;
      if (isTop == 1) { flip = flipTop; baseY = 0; }
      for (int y = 0; y < 64; y = y + 1) {
        for (int x = 0; x < 128; x = x + 1) {
          int px = x;
          int py = baseY + y;
          if (flip == 1) { px = 127 - x; py = baseY + 63 - y; }
          if (mirrorX == 1) { px = 127 - px; }
          if (mirrorY == 1) { py = 127 - py; }
          int dx = px * 2 - 127;
          int dy = py * 2 - 127;
          if (dx * dx + dy * dy <= 16384) {
            addLight(px, py, 0);
          } else {
            addGap(px, py, 0);
          }
        }
      }
      nextPanel();
    }
  }
}
