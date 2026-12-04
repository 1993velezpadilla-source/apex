# Stage 125 Evidence

Production qualification evidence.

- `monitoring_transition_policy.json` - safe deferred Reference/Monitoring transition policy.
- `../stage124/integration_success.json` - full Windows Debug + Release integration PASS.
- `../../SIGNAL_PATH_AUDIT.md` - production signal path.

## Current status

- Monitoring mode is a host-automatable parameter and editor toggle.
- Switching while the host reports playback/recording is queued until stop; the
  pending state is exposed via `isMonitoringModePendingStop()`.
- Core CI run `47273440348` and Windows integration runs `47273440659`/`47273456478` are in progress on the Stage 125 commit.
- Full broad DAW regression, Android ARM64, real-vocal ABX, and like-for-like CPU
  comparison remain open.
