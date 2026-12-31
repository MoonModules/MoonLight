"""reset_device puts a device back to what it boots with between recordings: a take's leftovers go, and what the device wires itself stays."""

import reset_device as rd

FITTED = rd.BOOT_WHERE_FITTED["Services"][0]   # the service a board with a card slot boots with


def _device(services):
    """A device whose Services card holds `services`, with every other boot module in place."""
    child = lambda t, n: {"name": n, "type": t}
    return {"modules": [
        {"name": "Layouts", "type": "Layouts", "children": [
            {**child("GridLayout", "Grid"), "controls": [{"name": "width", "value": rd.DEFAULT_GRID}, {"name": "height", "value": rd.DEFAULT_GRID}]}]},
        {"name": "Effects", "type": "Effects", "children": [{**child("Layer", "Layer"), "children": [child("TwinkleEffect", "Twinkle")]}]},
        {"name": "Drivers", "type": "Drivers", "children": [child("FixtureProfilesModule", "FixtureProfiles"), child("PreviewDriver", "Preview")]},
        {"name": "Services", "type": "Services", "children": [child(t, n) for t, n in services]},
    ]}


def _reset(monkeypatch, services):
    deleted, posted = [], []
    monkeypatch.setattr(rd, "_get", lambda host, path: _device(services))
    monkeypatch.setattr(rd, "_delete", lambda host, name: deleted.append(name) or True)
    monkeypatch.setattr(rd, "_post", lambda host, path, payload: posted.append(payload) or True)
    monkeypatch.setattr(rd, "clear_presets", lambda host: 0)
    monkeypatch.setattr(rd.time, "sleep", lambda s: None)
    return rd.reset("host"), deleted, posted


def test_a_board_with_a_card_slot_keeps_the_sd_card_service_it_boots_with(monkeypatch):
    rc, deleted, posted = _reset(monkeypatch, [("AudioService", "Audio"), (FITTED, "SdCard"), ("AnalogService", "Analog")])
    assert rc == 0
    assert deleted == ["Analog"]   # the take's own service goes; the two the device wired stay


def test_a_device_without_a_card_slot_is_given_no_sd_card_service(monkeypatch):
    rc, deleted, posted = _reset(monkeypatch, [("AudioService", "Audio")])
    assert (rc, deleted) == (0, [])
    assert not any(p.get("type") == FITTED for p in posted)
