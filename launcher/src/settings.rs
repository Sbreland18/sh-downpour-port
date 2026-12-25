//! Settings: the main Display, Graphics, ray tracing, upscaler and audio settings, written into the
//! active profile's `config/graphics.ini` and `audio.ini`, the files the game reads at start
//! (runtime/kernel/port_config.cpp, runtime/audio/audio_settings.cpp). A key the file does not
//! have yet is added; every other line is kept. Every setting is also in the game's own PC
//! Settings, which has the full list.
//!
//! Preset offers auto (the game picks for the GPU at every start, overriding the rows below)
//! and custom (the rows below as set); the levels are chosen in the game's PC Settings.

use std::fs;
use std::io;
use std::path::Path;

pub struct Setting {
    pub file: &'static str,
    pub key: &'static str,
    pub label: &'static str,
    pub group: &'static str,
    pub options: &'static [&'static str],
    /// The game's own default (its default file), shown when the file does not set it.
    pub default: &'static str,
}

const ON_OFF: &[&str] = &["on", "off"];

const fn graphics(group: &'static str, key: &'static str, label: &'static str, options: &'static [&'static str], default: &'static str) -> Setting {
    Setting { file: "graphics.ini", key, label, group, options, default }
}

const fn audio(key: &'static str, label: &'static str, options: &'static [&'static str], default: &'static str) -> Setting {
    Setting { file: "audio.ini", key, label, group: "AUDIO", options, default }
}

const RT: &str = "RAY AND PATH TRACING";

pub static SETTINGS: [Setting; 19] = [
    graphics("DISPLAY", "UnlockFrameRate", "Unlocked frame rate", ON_OFF, "on"),
    graphics("DISPLAY", "VSync", "VSync", ON_OFF, "on"),
    graphics("DISPLAY", "Borderless", "Borderless fullscreen", ON_OFF, "off"),
    graphics("DISPLAY", "HDR", "HDR10", ON_OFF, "off"),
    graphics("DISPLAY", "AspectRatio", "Aspect ratio", &["auto", "16:9", "16:10", "21:9", "32:9"], "auto"),
    graphics("GRAPHICS", "Preset", "Preset", &["custom", "auto"], "custom"),
    graphics("GRAPHICS", "Backend", "Graphics API", &["d3d12", "vulkan"], "d3d12"),
    graphics("GRAPHICS", "RenderTier", "Rendering tier", &["auto", "full", "ray_traced", "raster"], "auto"),
    graphics(RT, "RtShadows", "Ray-traced shadows", ON_OFF, "off"),
    graphics(RT, "RtAo", "Ray-traced ambient occlusion", ON_OFF, "off"),
    graphics(RT, "RtReflections", "Ray-traced reflections", ON_OFF, "off"),
    graphics(RT, "RtGi", "Ray-traced global illumination", ON_OFF, "off"),
    graphics(RT, "RtPathTracing", "Path tracing", ON_OFF, "off"),
    graphics("UPSCALERS", "Upscaler", "Upscaler", &["off", "fsr", "xess", "dlss"], "off"),
    graphics("UPSCALERS", "UpscalerMode", "Upscaler mode", &["native", "quality", "balanced", "performance", "ultraperformance"], "native"),
    graphics("UPSCALERS", "LowLatency", "Low latency", ON_OFF, "on"),
    audio("Volume", "Volume", &["1.0", "0.75", "0.5", "0.25", "0.0"], "1.0"),
    audio("DynamicRange", "Dynamic range", &["home_theater", "headphones", "night"], "home_theater"),
    audio("MuteOnFocusLoss", "Mute in the background", ON_OFF, "on"),
];

fn key_of(line: &str) -> Option<&str> {
    let t = line.trim();
    if t.starts_with('#') {
        return None;
    }
    Some(t.split_once('=')?.0.trim())
}

/// Whether the setting is offered here: Direct3D 12 is Windows only, so the graphics API is no choice elsewhere.
fn offered(s: &Setting) -> bool {
    cfg!(windows) || s.key != "Backend"
}

/// The rows of the Settings page, in order.
pub fn rows() -> Vec<&'static Setting> {
    SETTINGS.iter().filter(|s| offered(s)).collect()
}

/// A value as the Settings page shows it.
pub fn shown(value: &str) -> String {
    match value {
        "d3d12" => "Direct3D 12".into(),
        "fsr" => "AMD FSR".into(),
        "xess" => "Intel XeSS".into(),
        "dlss" => "NVIDIA DLSS".into(),
        "ultraperformance" => "Ultra performance".into(),
        "ray_traced" => "Ray traced".into(),
        "home_theater" => "Home theater".into(),
        _ if value.parse::<f32>().is_ok() => format!("{:.0}%", value.parse::<f32>().unwrap_or(0.0) * 100.0),
        _ => {
            let mut c = value.chars();
            c.next().map(|f| f.to_uppercase().collect::<String>() + c.as_str()).unwrap_or_default()
        }
    }
}

/// The option a shown value stands for (a file's own value that is not in the list stays).
pub fn option_of<'a>(s: &Setting, text: &'a str) -> &'a str
where
    'static: 'a,
{
    s.options.iter().find(|o| shown(o) == text).copied().unwrap_or(text)
}

/// A setting's value in a config folder (the game's default when the file lacks it).
pub fn read(config: &Path, s: &Setting) -> String {
    fs::read_to_string(config.join(s.file))
        .ok()
        .and_then(|text| {
            text.lines()
                .filter(|l| key_of(l).is_some_and(|k| k.eq_ignore_ascii_case(s.key)))
                .last()
                .and_then(|l| l.split_once('=').map(|(_, v)| v.trim().to_string()))
        })
        .unwrap_or_else(|| s.default.to_string())
}

/// Sets a setting in a config folder: its line replaced, or added at the end.
pub fn write(config: &Path, s: &Setting, value: &str) -> io::Result<()> {
    fs::create_dir_all(config)?;
    let path = config.join(s.file);
    let text = fs::read_to_string(&path).unwrap_or_else(|_| "# Written by the Downpour launcher; keys not listed keep the game's defaults.\n".into());
    let mut found = false;
    let mut lines: Vec<String> = text
        .lines()
        .map(|l| {
            if key_of(l).is_some_and(|k| k.eq_ignore_ascii_case(s.key)) {
                found = true;
                format!("{} = {value}", s.key)
            } else {
                l.to_string()
            }
        })
        .collect();
    if !found {
        lines.push(format!("{} = {value}", s.key));
    }
    let tmp = path.with_extension("ini.tmp");
    fs::write(&tmp, lines.join("\n") + "\n")?;
    fs::rename(tmp, path)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn writes_keep_the_rest() {
        let dir = std::env::temp_dir().join("downpour_launcher_settings");
        let _ = fs::remove_dir_all(&dir);
        let (a, b) = (dir.join("a"), dir.join("b"));
        let rt = SETTINGS.iter().find(|s| s.key == "RtShadows").unwrap();
        let vol = SETTINGS.iter().find(|s| s.key == "Volume").unwrap();
        // No file yet: the game's default.
        assert_eq!(read(&a, rt), "off");
        write(&a, rt, "on").unwrap();
        assert_eq!(read(&a, rt), "on");
        // An existing file: comments and other keys kept, the key replaced in place.
        fs::create_dir_all(&b).unwrap();
        fs::write(b.join("graphics.ini"), "# RtShadows = on means traced\nRtShadows = off\nRtLightRadius = 2\n").unwrap();
        write(&b, rt, "on").unwrap();
        assert_eq!(fs::read_to_string(b.join("graphics.ini")).unwrap(), "# RtShadows = on means traced\nRtShadows = on\nRtLightRadius = 2\n");
        // Audio goes to audio.ini.
        write(&a, vol, "0.5").unwrap();
        assert_eq!(read(&a, vol), "0.5");
        assert_eq!(fs::read_to_string(a.join("audio.ini")).unwrap().lines().last(), Some("Volume = 0.5"));
        // The keys and defaults are the game's own (its default files).
        let source = concat!(include_str!("../../runtime/kernel/port_config.cpp"), include_str!("../../runtime/audio/audio_settings.cpp"));
        for s in &SETTINGS {
            let line = format!("{} = {}", s.key, s.default);
            assert!(source.lines().any(|l| l.trim_end() == line), "{line}");
        }
        for s in &SETTINGS {
            assert!(s.options.contains(&s.default), "{}", s.key);
            for o in s.options {
                assert_eq!(option_of(s, &shown(o)), *o, "{}", s.key);
            }
        }
    }
}
