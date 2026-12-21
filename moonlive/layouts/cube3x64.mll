// Three 64x64 HUB75 panels on a cube's three visible faces, projected onto a 128x128 corner view. The chain clocks the top, right and left face, each declared with beginPanel(64, 64); the canvas corners outside the cube stay unaddressed.

class Cube3x64Layout {
  byte correctX = 0; // widens the center for the viewing angle, 0 the plain projection
  byte correctY = 0; // shortens tall subjects for the viewing angle, 0 the plain projection

  int dimensions() { return 2; }

  string tags() { return "💫"; }

  void defineControls() {
    addControl("correctX", correctX, 0, 31); // 15 rounded faces in a side-by-side camera test
    addControl("correctY", correctY, 0, 31); // 12 in the same test
  }

  // A cubic offset that vanishes at the edges and the center: some samples repeat and others skip, and every light stays on.
  void project(int x, int y) {
    int a = 2 * x - 127;
    int b = 2 * y - 127;
    int dx = a * (16129 - a * a) * correctX;
    int dy = b * (16129 - b * b) * correctY;
    // Round to the nearest pixel before the division.
    if (dx > 0) { dx = dx + 1612900; } else { dx = dx - 1612900; }
    if (dy > 0) { dy = dy + 1612900; } else { dy = dy - 1612900; }
    addLight(x - dx / 3225800, y + dy / 3225800, 0);
  }

  void placeLights() {
    beginPanel(64, 64);
    for (int v = 0; v < 64; v = v + 1) {
      for (int u = 0; u < 64; u = u + 1) {
        int y = 63 - u + v;
        if (u + v > 63) { y = y + 1; }
        project(u + v, y / 2);
      }
    }
    beginPanel(64, 64);
    for (int v = 0; v < 64; v = v + 1) {
      for (int u = 0; u < 64; u = u + 1) {
        project(127 - v, 32 + (v + 1) / 2 + u);
      }
    }
    beginPanel(64, 64);
    for (int v = 0; v < 64; v = v + 1) {
      for (int u = 0; u < 64; u = u + 1) {
        project(63 - u, 127 - (u + 1) / 2 - v);
      }
    }
    nextPanel();
  }
}
