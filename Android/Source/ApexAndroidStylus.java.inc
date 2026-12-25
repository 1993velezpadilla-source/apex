    // Compiled inside JUCE's ComponentPeerView. A peer can be a separate
    // WindowManager window, so observing just Activity.dispatchTouchEvent
    // would miss both contacts and hover in floating editors.
    private static native void handleApexPen(long host, int action, float x, float y, long time);
    private int apexPenId = -1;
    private boolean apexHovering;
    private final int[] apexOrigin = new int[2];

    private static boolean apexIsPen(MotionEvent event, int index) {
        int tool = event.getToolType(index);
        return tool == MotionEvent.TOOL_TYPE_STYLUS || tool == MotionEvent.TOOL_TYPE_ERASER;
    }

    private static boolean apexCancelled(MotionEvent event) {
        return event.getActionMasked() == MotionEvent.ACTION_CANCEL
                || (Build.VERSION.SDK_INT >= 33 && (event.getFlags() & MotionEvent.FLAG_CANCELED) != 0);
    }

    // Keep TrackPlaylistPanel's single-contact lift check in JUCE source
    // indices. The dedicated pen source is outside the finger range 0..99.
    public static int apexReleasedSource(MotionEvent event) {
        if (apexCancelled(event)) return -1;
        return apexIsPen(event, 0) ? 100 : event.getPointerId(0);
    }

    private void apexEndHover(long time) {
        if (!apexHovering) return;
        apexHovering = false;
        if (host != 0) handleApexPen(host, MotionEvent.ACTION_HOVER_EXIT, 0, 0, time);
    }

    private void apexCancelPen(long time) {
        apexEndHover(time);
        if (apexPenId < 0) return;
        apexPenId = -1;
        if (host != 0) handleApexPen(host, MotionEvent.ACTION_CANCEL, 0, 0, time);
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (!focused) apexCancelPen(android.os.SystemClock.uptimeMillis());
    }

    @Override
    protected void onDetachedFromWindow() {
        apexCancelPen(android.os.SystemClock.uptimeMillis());
        super.onDetachedFromWindow();
    }

    @Override
    public PointerIcon onResolvePointerIcon(MotionEvent event, int index) {
        // Suppress only the platform stylus glyph. A null reference would
        // restore the system default. Keep mouse icons and TalkBack intact.
        if (host != 0 && apexIsPen(event, index) && !accessibilityManager.isTouchExplorationEnabled())
            return PointerIcon.getSystemIcon(getContext(), PointerIcon.TYPE_NULL);
        return super.onResolvePointerIcon(event, index);
    }

    @Override
    public boolean onHoverEvent(MotionEvent event) {
        if (host == 0) return false;
        int action = event.getActionMasked();
        long time = event.getEventTime();
        if (accessibilityManager.isTouchExplorationEnabled()) {
            apexEndHover(time);
            if (host != 0) handleAccessibilityHover(host, action, event.getRawX(), event.getRawY(), time);
            return true;
        }
        if (!apexIsPen(event, 0)) {
            apexEndHover(time);
            return false;
        }
        if (apexPenId >= 0) return true; // A late hover exit cannot lift the pen.
        if (action == MotionEvent.ACTION_HOVER_ENTER || action == MotionEvent.ACTION_HOVER_MOVE) {
            apexHovering = true;
            handleApexPen(host, action, event.getRawX(), event.getRawY(), time);
        } else {
            apexEndHover(time);
        }
        return true;
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        if (host == 0) return false;
        int action = event.getActionMasked();
        long time = event.getEventTime();
        boolean down = action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN;
        boolean up = action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP;
        boolean all = action == MotionEvent.ACTION_MOVE || action == MotionEvent.ACTION_CANCEL;
        if (!down && !up && !all) return false;

        if (action == MotionEvent.ACTION_DOWN && apexPenId >= 0) apexCancelPen(time);
        if (down) apexEndHover(time);

        // DOWN/UP change one contact. MOVE/CANCEL can affect all contacts.
        // Indices may change mid-stroke, but a pointer ID stays with the tip.
        int first = all ? 0 : event.getActionIndex();
        int last = all ? event.getPointerCount() : first + 1;
        if (last > 1 && Build.VERSION.SDK_INT < 29) getLocationOnScreen(apexOrigin);
        for (int i = first; i < last && host != 0; ++i) {
            int id = event.getPointerId(i);
            float x = i == 0 ? event.getRawX() : Build.VERSION.SDK_INT >= 29
                    ? event.getRawX(i) : event.getX(i) + apexOrigin[0];
            float y = i == 0 ? event.getRawY() : Build.VERSION.SDK_INT >= 29
                    ? event.getRawY(i) : event.getY(i) + apexOrigin[1];

            if (id == apexPenId || apexIsPen(event, i)) {
                // JUCE has one pen source. Ignore an unowned move or release,
                // including late events after cancellation or focus loss.
                if (down && apexPenId < 0) {
                    apexPenId = id;
                    handleApexPen(host, MotionEvent.ACTION_DOWN, x, y, time);
                } else if (id == apexPenId && (up || action == MotionEvent.ACTION_CANCEL)) {
                    apexPenId = -1;
                    handleApexPen(host, apexCancelled(event) ? MotionEvent.ACTION_CANCEL
                                                             : MotionEvent.ACTION_UP, x, y, time);
                } else if (id == apexPenId && action == MotionEvent.ACTION_MOVE) {
                    handleApexPen(host, action, x, y, time);
                }
            } else if (down) {
                handleMouseDown(host, id, x, y, time);
            } else if (action == MotionEvent.ACTION_MOVE) {
                handleMouseDrag(host, id, x, y, time);
            } else {
                handleMouseUp(host, id, x, y, time);
            }
        }
        if (action == MotionEvent.ACTION_CANCEL) apexCancelPen(time);
        return true;
    }
