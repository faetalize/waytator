"""palm rejection: touches on the image are ignored while a pen is near, and for a while after it leaves. the pen
here is one libinput doesn't know to be part of the touchscreen, so it is waytator that does the ignoring.
positions in image pixels unless they say window."""

from __future__ import annotations

import time

import pytest
from simtouch import Timeline

from harness.geometry import middle
from harness.hands import PAUSE

NEAR = 4
# the delay touch stays ignored for once the pen has left, unless the settings say otherwise
DELAY = 0.5


def hover(session, x, y, eraser=False):
    mark = session.report.mark()
    session.hands.pen_hover(session.at(x, y), eraser=eraser)
    session.report.wait("pen", mark, lambda event: event["phase"] == "proximity-in")


def leave(session):
    """take the pen out of range, and the moment it went."""
    mark = session.report.mark()
    session.hands.rig.pen.leave()
    left = time.monotonic()
    session.report.wait("pen", mark, lambda event: event["phase"] == "proximity-out")
    return left


def move_pen(session, start, end, duration=0.2):
    hands = session.hands
    timeline = Timeline()
    points = [(start[0] + (end[0] - start[0]) * step / 10, start[1] + (end[1] - start[1]) * step / 10)
              for step in range(1, 11)]
    timeline.follow(0, ((session.at(*point)) for point in points),
                    lambda point: hands.rig.pen.move(*hands.device(point)), 10 / duration)
    timeline.run()


def wait_ignored(session, mark, fingers):
    """wait for this many touches to have landed and lifted, every one of them ignored. the line for a touch's end
    comes after whatever it led to, so once they are all there, anything the touches did is in the report."""
    session.report.wait("touch", mark, lambda event: (
        len([e for e in session.report.since(mark, "touch") if e["phase"] == "end"]) >= fingers))
    touches = session.report.since(mark, "touch")
    assert sorted(event["phase"] for event in touches) == ["begin"] * fingers + ["end"] * fingers, touches
    assert all(event.get("rejected") is True for event in touches), touches
    assert all(event["down"] == 0 for event in touches), touches


def tap_lands(session, at, mark):
    """a one finger tap with the brush, and whether it left a dot."""
    session.hands.tap(at)
    session.report.wait("touch", mark, lambda event: event["phase"] == "end")
    return bool(session.report.since(mark, "stroke"))


def history(session, mark):
    return session.report.since(mark, "undo", "redo")


def finger_line(session, start, end):
    mark = session.report.mark()
    session.hands.drag(session.at(*start), session.at(*end))
    return session.report.wait("stroke", mark)


def test_touches_are_ignored_while_the_pen_is_near(waytator):
    session = waytator("brush")
    # something to undo, drawn before the pen comes
    first = finger_line(session, (400, 300), (700, 300))
    assert (first["strokes"], first["undo_depth"]) == (1, 1)
    hover(session, 1100, 650)
    view = session.view

    # a finger drag draws nothing
    mark = session.report.mark()
    session.hands.drag(session.at(500, 450), session.at(800, 450))
    wait_ignored(session, mark, 1)
    assert session.report.since(mark, "stroke", "cancel") == []

    # two fingers lifting quickly undo nothing
    mark = session.report.mark()
    session.hands.fingers([session.at(500, 600), session.at(700, 600)])
    wait_ignored(session, mark, 2)
    assert history(session, mark) == []

    # a pinch zooms nothing
    mark = session.report.mark()
    session.hands.fingers([session.at(780, 500), session.at(820, 500)],
                          [session.at(600, 500), session.at(1000, 500)], duration=0.4)
    wait_ignored(session, mark, 2)
    assert session.app.settled_view(mark).rect == pytest.approx(view.rect, abs=1)


def test_three_fingers_lifting_quickly_redo_nothing(waytator):
    session = waytator("brush")
    finger_line(session, (400, 300), (700, 300))
    # with no pen about, two fingers undo the line, so there is something to redo
    mark = session.report.mark()
    session.hands.fingers([session.at(500, 600), session.at(700, 600)])
    session.report.wait("undo", mark)
    hover(session, 1100, 650)

    mark = session.report.mark()
    session.hands.fingers([session.at(500, 600), session.at(700, 600), session.at(900, 600)])
    wait_ignored(session, mark, 3)
    assert history(session, mark) == []


def test_a_palm_landing_during_a_pen_stroke_leaves_it_alone(waytator):
    session = waytator("brush")
    pen = session.hands.rig.pen
    mark = session.report.mark()
    session.hands.pen_hover(session.at(400, 400))
    pen.press(0.6)
    time.sleep(PAUSE)
    move_pen(session, (400, 400), (700, 400))

    # the side of the hand comes down in two places while the pen keeps drawing
    palm = [session.hands.rig.screen.finger(major=200), session.hands.rig.screen.finger(major=200)]
    with session.hands.rig.screen.frame():
        palm[0].down(*session.hands.device(session.at(800, 650)))
        palm[1].down(*session.hands.device(session.at(950, 700)))
    time.sleep(PAUSE)
    move_pen(session, (700, 400), (1000, 400))
    time.sleep(PAUSE)
    pen.lift()
    stroke = session.report.wait("stroke", mark)
    with session.hands.rig.screen.frame():
        for contact in palm:
            contact.up()

    # both parts of the palm reached the canvas, and were ignored, before the line was done. sway 1.12 never tells
    # the app they lifted: it forgets the touches that came down while the pen was down, so no ends are waited for
    touches = [event for event in session.report.events()[mark:session.report.events().index(stroke)]
               if event["event"] == "touch"]
    assert [(event["phase"], event.get("rejected")) for event in touches] == [("begin", True)] * 2, touches
    assert stroke["bbox"] == pytest.approx([400, 400, 1000, 400], abs=NEAR)
    assert (stroke["strokes"], stroke["undo_depth"]) == (1, 1)
    assert session.report.since(mark, "cancel") == []


@pytest.mark.pen_and_touch_at_once
def test_the_pen_coming_near_calls_off_a_palm_already_drawing(waytator):
    session = waytator("brush")
    hands = session.hands
    mark = session.report.mark()
    palm = hands.rig.screen.finger(major=200)
    palm.down(*hands.device(session.at(500, 500)))
    time.sleep(PAUSE)
    hands.move_finger(palm, session.at(500, 500), session.at(700, 500))
    time.sleep(PAUSE)

    hands.pen_hover(session.at(1100, 300))
    cancel = session.report.wait("cancel", mark)
    assert (cancel["what"], cancel["tool"]) == ("stroke", "brush")
    assert (cancel["strokes"], cancel["undo_depth"]) == (0, 0)

    # the rest of it does nothing either
    hands.move_finger(palm, session.at(700, 500), session.at(900, 500))
    time.sleep(PAUSE)
    palm.up()
    session.report.wait("touch", mark, lambda event: event["phase"] == "end")
    assert session.report.since(mark, "stroke") == []
    assert history(session, mark) == []


@pytest.mark.pen_and_touch_at_once
def test_a_palm_resting_before_the_pen_leaves_the_pen_free_to_draw(waytator):
    """the palm's touch was only turned away from the gestures, and a gesture holding a point from the touchscreen
    ignores the pen until that point ends, so the pen drew nothing while the palm rested"""
    session = waytator("brush")
    hands = session.hands
    mark = session.report.mark()
    palm = hands.rig.screen.finger(major=200)
    palm.down(*hands.device(session.at(500, 700)))
    time.sleep(PAUSE)
    hands.move_finger(palm, session.at(500, 700), session.at(600, 700))
    time.sleep(PAUSE)

    hands.pen_hover(session.at(400, 300))
    session.report.wait("cancel", mark)
    hands.pen_draw(session.at(400, 300), session.at(1000, 300))
    stroke = session.report.wait("stroke", mark)
    palm.up()

    assert stroke["tool"] == "brush"
    assert stroke["bbox"] == pytest.approx([400, 300, 1000, 300], abs=NEAR)
    assert (stroke["strokes"], stroke["undo_depth"]) == (1, 1)


def test_touch_comes_back_after_the_delay(waytator):
    session = waytator("brush")
    hover(session, 1100, 650)
    left = leave(session)

    mark = session.report.mark()
    time.sleep(max(0.0, left + 0.1 - time.monotonic()))
    assert not tap_lands(session, session.at(500, 400), mark)
    assert session.report.since(mark, "touch")[0].get("rejected") is True

    mark = session.report.mark()
    time.sleep(max(0.0, left + DELAY + 0.5 - time.monotonic()))
    assert tap_lands(session, session.at(600, 400), mark)
    assert not any(event.get("rejected") for event in session.report.since(mark, "touch"))


def test_the_delay_follows_the_setting(waytator):
    session = waytator("brush", palm_rejection_delay="1500")
    hover(session, 1100, 650)
    left = leave(session)

    # touch would be back by now with the usual delay
    mark = session.report.mark()
    time.sleep(max(0.0, left + 1.0 - time.monotonic()))
    assert not tap_lands(session, session.at(500, 400), mark)

    mark = session.report.mark()
    time.sleep(max(0.0, left + 2.0 - time.monotonic()))
    assert tap_lands(session, session.at(600, 400), mark)


def test_touch_comes_back_after_the_pen_is_unplugged_while_hovering(waytator, compositor, identity):
    session = waytator("brush")
    hover(session, 1100, 650)
    session.hands.rig.unplug_pen(compositor if identity == "isolated" else None)
    unplugged = time.monotonic()

    mark = session.report.mark()
    time.sleep(max(0.0, unplugged + DELAY + 0.5 - time.monotonic()))
    assert tap_lands(session, session.at(600, 400), mark)
    assert not any(event.get("rejected") for event in session.report.since(mark, "touch"))


def test_a_resting_palm_stays_ignored_after_the_delay(waytator):
    session = waytator("brush")
    hands = session.hands
    hover(session, 1100, 650)
    mark = session.report.mark()
    palm = hands.rig.screen.finger(major=200)
    palm.down(*hands.device(session.at(500, 500)))
    session.report.wait("touch", mark, lambda event: event["phase"] == "begin")
    left = leave(session)

    # long after touch has come back, the palm that landed while the pen was near starts to slide
    time.sleep(max(0.0, left + DELAY + 0.5 - time.monotonic()))
    hands.move_finger(palm, session.at(500, 500), session.at(800, 500))
    time.sleep(PAUSE)
    palm.up()
    wait_ignored(session, mark, 1)
    assert session.report.since(mark, "stroke", "cancel") == []

    # and a fresh touch works
    mark = session.report.mark()
    assert tap_lands(session, session.at(600, 300), mark)


def test_the_eraser_end_counts_as_near(waytator):
    session = waytator("brush")
    # a line drawn with a finger, for the eraser to have something
    finger_line(session, (500, 450), (900, 450))

    mark = session.report.mark()
    hover(session, 1100, 650, eraser=True)
    session.report.wait("tool", mark, lambda event: event["tool"] == "eraser")

    # a finger across the line erases nothing while the eraser end is near
    mark = session.report.mark()
    session.hands.drag(session.at(700, 350), session.at(700, 550))
    wait_ignored(session, mark, 1)
    assert session.report.since(mark, "erase") == []


def test_the_toolbar_still_takes_taps(waytator):
    # passes without palm rejection too. it keeps palm rejection to the image
    session = waytator("brush")
    hover(session, 1100, 650)
    session.tap_button("highlighter")
    session.tap_button("brush")


def test_the_selection_buttons_still_take_taps(waytator):
    session = waytator("brush")
    finger_line(session, (500, 450), (900, 450))
    session.tap_button("select")
    # the line picked with a finger before the pen comes, which puts its buttons beside it
    mark = session.report.mark()
    session.hands.tap(session.at(700, 450))
    view = session.report.wait("view", mark, lambda event: "delete" in event.get("selection", {}))
    hover(session, 1100, 650)

    mark = session.report.mark()
    session.hands.tap(middle(view["selection"]["delete"]))
    deleted = session.report.wait("delete", mark)
    assert deleted["strokes"] == 0
    assert not any(event.get("rejected") for event in session.report.since(mark, "touch"))


def test_switched_off_touches_work_with_the_pen_near(waytator):
    # passes without palm rejection too. it shows switching it off gives touch back
    session = waytator("brush", palm_rejection="false")
    hover(session, 1100, 650)

    mark = session.report.mark()
    session.hands.drag(session.at(500, 400), session.at(800, 400))
    stroke = session.report.wait("stroke", mark)
    assert stroke["bbox"] == pytest.approx([500, 400, 800, 400], abs=NEAR)
    assert not any(event.get("rejected") for event in session.report.since(mark, "touch"))
