# NARM GPU asset residency

Keep reusable textures, fonts, glyphs, sprites, icons and image tiles resident
in GPU VRAM. Upload them on first use or at load time. A frame, pass flush,
camera move or UI redraw must never trigger another upload of unchanged assets.
Pass stable GPU addresses in draw records. Upload new or changed ranges only.

Fence or check completion before replacing memory the GPU can still read.
Invalidate residency after heap ownership changes, reset, interrupted writes,
or actual eviction. Keep the realtime NARM loop running while the GPU is busy
and queue presentation only when it is available.

# Firmware update location

Apply every MPC-2350 firmware source update directly in
`C:\Users\enzob\OneDrive\Documentos\RP2350_GP_Computer\MPC-2350_Firmware`.
Preserve existing staged, unstaged and untracked work in this checkout.
Use this checkout as the firmware implementation and source validation location.
Use other worktrees or snapshots only as read-only firmware references.
