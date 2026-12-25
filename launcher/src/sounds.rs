//! Subtle muteable UI sounds (CLAUDE.md §11), synthesised here at start (no audio files): a drop of
//! water for presses and a soft breath of rain when the page changes. They play
//! through the Windows PlaySound API from memory. "UI sounds" in the sidebar turns them off
//! (launcher.ini `UiSounds = off`). Elsewhere than Windows they are silent for now.

use std::sync::OnceLock;
use std::sync::atomic::{AtomicBool, Ordering};

static ENABLED: AtomicBool = AtomicBool::new(true);

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Sound {
    Click,
    Page,
}

const RATE: u32 = 22050;

/// A mono 16-bit WAV file of `samples` (-1..1).
fn wav(samples: &[f32]) -> Vec<u8> {
    let data_len = (samples.len() * 2) as u32;
    let mut out = Vec::with_capacity(44 + data_len as usize);
    out.extend_from_slice(b"RIFF");
    out.extend_from_slice(&(36 + data_len).to_le_bytes());
    out.extend_from_slice(b"WAVEfmt ");
    out.extend_from_slice(&16u32.to_le_bytes());
    out.extend_from_slice(&1u16.to_le_bytes()); // PCM
    out.extend_from_slice(&1u16.to_le_bytes()); // mono
    out.extend_from_slice(&RATE.to_le_bytes());
    out.extend_from_slice(&(RATE * 2).to_le_bytes());
    out.extend_from_slice(&2u16.to_le_bytes());
    out.extend_from_slice(&16u16.to_le_bytes());
    out.extend_from_slice(b"data");
    out.extend_from_slice(&data_len.to_le_bytes());
    for s in samples {
        out.extend_from_slice(&((s.clamp(-1.0, 1.0) * 32767.0) as i16).to_le_bytes());
    }
    out
}

/// A small deterministic noise source (xorshift), so the sounds are the same every run.
struct Noise(u32);
impl Noise {
    fn next(&mut self) -> f32 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 17;
        self.0 ^= self.0 << 5;
        (self.0 as f32 / u32::MAX as f32) * 2.0 - 1.0
    }
}

/// A drop falling into water: a tone that rises as its bubble closes, with a faint tick at the start.
pub fn click_samples() -> Vec<f32> {
    let n = (RATE as f32 * 0.045) as usize;
    let mut noise = Noise(0x1234_5678);
    let mut phase = 0.0f32;
    (0..n)
        .map(|i| {
            let t = i as f32 / RATE as f32;
            let hz = 620.0 + 900.0 * (t / 0.03).min(1.0);
            phase += std::f32::consts::TAU * hz / RATE as f32;
            phase.sin() * 0.22 * (t / 0.002).min(1.0) * (-t / 0.009).exp() + noise.next() * 0.03 * (-t / 0.001).exp()
        })
        .collect()
}

/// Rain heard for a moment through a door: soft noise that swells and fades, with a few drops in it.
pub fn page_samples() -> Vec<f32> {
    let n = (RATE as f32 * 0.24) as usize;
    let end = n as f32 / RATE as f32;
    let mut noise = Noise(0x9E37_79B9);
    let (mut slow, mut fast, mut patter) = (0.0f32, 0.0f32, 0.0f32);
    (0..n)
        .map(|i| {
            let t = i as f32 / RATE as f32;
            let raw = noise.next();
            // Two one-pole low-passes: their difference keeps the middle of the noise.
            fast += 0.45 * (raw - fast);
            slow += 0.06 * (raw - slow);
            // Now and then a sample far out of the ordinary starts a drop, which dies in a millisecond.
            patter = if noise.next() > 0.985 { 1.0 } else { patter * 0.95 };
            let swell = (std::f32::consts::PI * t / end).sin().powi(2);
            (fast - slow) * (0.22 + 0.25 * patter) * swell
        })
        .collect()
}

fn bank() -> &'static (Vec<u8>, Vec<u8>) {
    static BANK: OnceLock<(Vec<u8>, Vec<u8>)> = OnceLock::new();
    BANK.get_or_init(|| (wav(&click_samples()), wav(&page_samples())))
}

pub fn set_enabled(on: bool) {
    ENABLED.store(on, Ordering::Relaxed);
}

pub fn enabled() -> bool {
    ENABLED.load(Ordering::Relaxed)
}

pub fn play(sound: Sound) {
    if !enabled() {
        return;
    }
    let (click, page) = bank();
    let _ = platform::play(if sound == Sound::Click { click } else { page });
}

/// UI sounds play on Windows only (platform::play).
pub const AVAILABLE: bool = cfg!(windows);

#[cfg(windows)]
mod platform {
    use windows::Win32::Media::Audio::{PlaySoundW, SND_ASYNC, SND_MEMORY, SND_NODEFAULT};
    use windows::core::PCWSTR;

    /// `data` is a whole WAV file that lives for the program (the bank), as SND_ASYNC with
    /// SND_MEMORY needs.
    pub fn play(data: &'static [u8]) -> bool {
        unsafe { PlaySoundW(PCWSTR(data.as_ptr().cast()), None, SND_MEMORY | SND_ASYNC | SND_NODEFAULT).as_bool() }
    }
}

#[cfg(not(windows))]
mod platform {
    // VERIFIED_NOOP: no UI sound output outside Windows yet (the launcher works without it).
    pub fn play(_: &'static [u8]) -> bool {
        false
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Writes the two sounds as .wav files to DOWNPOUR_SOUND_DIR and plays them (by hand).
    #[test]
    #[ignore]
    fn write_and_play() {
        let Some(dir) = std::env::var_os("DOWNPOUR_SOUND_DIR") else { return };
        let dir = std::path::PathBuf::from(dir);
        let (click, page) = bank();
        std::fs::write(dir.join("ui-click.wav"), click).unwrap();
        std::fs::write(dir.join("ui-page.wav"), page).unwrap();
        assert!(platform::play(page), "PlaySound refused the page sound");
        std::thread::sleep(std::time::Duration::from_millis(300));
        assert!(platform::play(click), "PlaySound refused the click");
        std::thread::sleep(std::time::Duration::from_millis(100));
    }

    #[test]
    fn sounds_are_short_quiet_wavs() {
        for (samples, max_ms) in [(click_samples(), 45), (page_samples(), 240)] {
            assert!(samples.len() as u32 <= RATE * max_ms / 1000);
            let peak = samples.iter().fold(0.0f32, |m, s| m.max(s.abs()));
            assert!(peak > 0.05 && peak < 0.5, "subtle, not silent: peak {peak}");
            assert!(samples.last().unwrap().abs() < 0.01, "decays to silence");
        }
        let w = wav(&click_samples());
        assert_eq!(&w[0..4], b"RIFF");
        assert_eq!(&w[8..16], b"WAVEfmt ");
        assert_eq!(u32::from_le_bytes(w[4..8].try_into().unwrap()) as usize, w.len() - 8);
        set_enabled(false);
        play(Sound::Click); // silent when off
        set_enabled(true);
    }
}
