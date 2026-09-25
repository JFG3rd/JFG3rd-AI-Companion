# GestureEngine

Expressive head gestures as keyframes (`src/Gestures.h`), played by
`MotionController::startGesture()` as the `Gesture` owner. Started early
(2026-09-25) with **tantrum**: quick "no, no, no" shakes, then an exasperated
look up at the ceiling with the eyes rolled up, then back.

Why gestures take ownership here (the original plan was offsets on top of the
base pose): a gesture is the only thing allowed past the everyday pitch limit
(`MotionConfig::gesture_limits`), and taking ownership guarantees it ends where
it started. A command arriving mid-gesture cancels it, returning to the start
pose first. Small offset gestures (nods, tilts, recoil) that blend with
tracking can still be added the planned way in Milestone 7/8.
