# Stage 144.1 — portable compiler recovery

Initial run 47539269631 failed on both Linux and Windows at the same GCC -Wdangling-reference warning in the report initializer-list loop, promoted to error by -Werror. Replaced that loop with explicit calls using const Audio& and named source objects. No DSP changes, no warning suppression. Added hard checks that the two level-matched copies remain within 0.950001 peak and agree within 0.00001 dB RMS for non-silent input. No executable or successful rerun claimed before CI verification.
