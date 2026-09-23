# GestureEngine (Milestone 8)

Head gestures (nods, shakes, tilts, recoil, lean, look-away/return) applied as
temporary *offsets* on top of the MotionController base pose. Gestures do not
take ownership of the head (see MotionOwner in lib/MotionController), so
tracking resumes smoothly when a gesture ends. No code yet (out of scope for Milestone 1).
