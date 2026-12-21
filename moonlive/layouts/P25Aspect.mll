// 128 x 128 corner view. Physical chain clocks upper, right, left.
// Each face emits 4096 LEDs. Unaddressed corner pixels have no wire slots.
class P25Aspect {
  // Keep the perimeter fixed. Widen the center and shorten tall subjects.
  void project(int x, int y) {
    int a = 2 * x - 127;
    int b = 2 * y - 127;
    // Cubic offsets vanish at the edges. Round to the nearest pixel before division.
    int dx = a * (16129 - a * a) * 15;
    int dy = b * (16129 - b * b) * 12;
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
