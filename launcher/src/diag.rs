//! Step 1, the hardware diagnostic: GPU, video memory, RAM, Windows, and what Direct3D 12
//! reports (feature level, shader model, DXR tier). The rendering tier follows the game's own
//! rules (runtime/gpu/render_caps.cpp, ChooseTier); the game decides again at each start.

pub struct Row {
    pub label: String,
    pub value: String,
    /// 0 fine, 1 a warning, 2 the game cannot use it.
    pub level: i32,
}

pub struct Report {
    pub rows: Vec<Row>,
    pub tier_title: String,
    pub tier_body: String,
    pub tier_level: i32,
}

#[derive(Default)]
struct Gpu {
    name: String,
    vendor_id: u32,
    vram_mb: u64,
    feature_level: u32, // 0xC2 = 12_2, 0 = no D3D12 device
    shader_model: u32,  // 0x60 = 6.0 ... 0x69 = 6.9
    dxr_tier: u32,      // 10 = 1.0, 11 = 1.1, 12 = 1.2
    vulkan: u32,        // outside Windows: the device's Vulkan version (VK_MAKE_API_VERSION), 0 = none
    ray_query: bool,    // outside Windows: VK_KHR_ray_query and VK_KHR_acceleration_structure
    error: String,
}

impl Gpu {
    fn vendor(&self) -> &'static str {
        match self.vendor_id {
            0x10DE => "NVIDIA",
            0x1002 => "AMD",
            0x8086 => "Intel",
            _ => "other",
        }
    }

    /// GeForce RTX 50 series, by name, as RenderCaps::Rtx50 decides it.
    fn rtx50(&self) -> bool {
        let name = self.name.to_lowercase();
        if self.vendor_id != 0x10DE {
            return false;
        }
        if name.contains("blackwell") {
            return true;
        }
        match name.find("rtx 50") {
            Some(at) => name[at + 6..].chars().take(2).filter(|c| c.is_ascii_digit()).count() == 2,
            None => false,
        }
    }
}

fn level_text(fl: u32) -> String {
    if fl == 0 { "none".into() } else { format!("{}_{}", fl >> 4, fl & 0xF) }
}

pub fn run() -> Report {
    let gpu = platform::gpu();
    let (ram_mb, windows) = (platform::ram_mb(), platform::windows_version());
    let mut rows = Vec::new();
    let mut row = |label: &str, value: String, level: i32| rows.push(Row { label: label.into(), value, level });

    if gpu.name.is_empty() {
        row("GPU", format!("not found ({})", gpu.error), 2);
    } else {
        row("GPU", format!("{} ({})", gpu.name, gpu.vendor()), 0);
        row("Video memory", format!("{:.1} GB", gpu.vram_mb as f64 / 1024.0), if gpu.vram_mb < 2048 { 1 } else { 0 });
    }
    row("System memory", format!("{:.1} GB", ram_mb as f64 / 1024.0), if ram_mb < 8 * 1024 { 1 } else { 0 });
    row(if cfg!(windows) { "Windows" } else { "System" }, windows.0, if windows.1 { 0 } else { 1 });
    if !cfg!(windows) {
        return vulkan_report(gpu, rows);
    }
    let d3d12 = gpu.feature_level >= 0xB0;
    row(
        "Direct3D 12",
        if d3d12 { format!("feature level {}", level_text(gpu.feature_level)) } else { format!("not available {}", gpu.error) },
        if d3d12 { 0 } else { 2 },
    );
    if d3d12 {
        row(
            "Shader model",
            format!("{}.{} (the game's own runtime can raise it)", gpu.shader_model >> 4, gpu.shader_model & 0xF),
            if gpu.shader_model >= 0x66 { 0 } else { 1 },
        );
        let dxr = match gpu.dxr_tier {
            0 => "no ray tracing".to_string(),
            t => format!("DXR {}.{}", t / 10, t % 10),
        };
        row("Ray tracing", dxr, if gpu.dxr_tier >= 11 { 0 } else { 1 });
        row(
            "Neural rendering",
            "SM 6.10 LinAlg: the game checks it at start".into(),
            1,
        );
    }

    // The tier: 1 RTX 50 + DLSS, 2 any other GPU with DXR 1.1, 3 raster.
    let (tier_title, tier_body, tier_level) = if !d3d12 {
        ("CANNOT RUN".to_string(), "The game needs a Direct3D 12 GPU (feature level 11_0 or newer).".to_string(), 2)
    } else if gpu.dxr_tier >= 11 && gpu.rtx50() {
        (
            "TIER 1: FULL PATH TRACING".into(),
            "GeForce RTX 50: full path tracing, with DLSS when its module is on.".into(),
            0,
        )
    } else if gpu.dxr_tier >= 11 {
        (
            "TIER 2: RAY TRACED".into(),
            format!("{}: path tracing / hybrid ray tracing, with DLSS, FSR or XeSS.", gpu.vendor()),
            0,
        )
    } else {
        ("TIER 3: RASTER".into(), "No DXR 1.1: the original renderer, with the PC improvements.".into(), 1)
    };
    Report { rows, tier_title, tier_body, tier_level }
}

/// Outside Windows the game runs on Vulkan 1.3 (docs/phase6-linux.md): the same tiers, from
/// what Vulkan reports.
fn vulkan_report(gpu: Gpu, mut rows: Vec<Row>) -> Report {
    let (major, minor, patch) = (gpu.vulkan >> 22, (gpu.vulkan >> 12) & 0x3FF, gpu.vulkan & 0xFFF);
    let vulkan = gpu.vulkan >= (1 << 22 | 3 << 12);
    rows.push(Row {
        label: "Vulkan".into(),
        value: if gpu.vulkan == 0 {
            format!("not available ({})", gpu.error)
        } else if vulkan {
            format!("{major}.{minor}.{patch}")
        } else {
            format!("{major}.{minor}.{patch} (the game needs 1.3)")
        },
        level: if vulkan { 0 } else { 2 },
    });
    if vulkan {
        rows.push(Row {
            label: "Ray tracing".into(),
            value: if gpu.ray_query { "VK_KHR_ray_query".into() } else { "no ray queries".into() },
            level: if gpu.ray_query { 0 } else { 1 },
        });
    }
    let (tier_title, tier_body, tier_level) = if !vulkan {
        ("CANNOT RUN".to_string(), "The game needs a Vulkan 1.3 GPU and driver.".to_string(), 2)
    } else if gpu.ray_query {
        ("TIER 2: RAY TRACED".into(), format!("{}: hybrid ray tracing on Vulkan (no upscalers on Linux yet).", gpu.vendor()), 0)
    } else {
        ("TIER 3: RASTER".into(), "No ray queries: the original renderer, with the PC improvements.".into(), 1)
    };
    Report { rows, tier_title, tier_body, tier_level }
}

/// Connected controllers and their buttons.
pub fn controllers() -> Vec<platform::Pad> {
    platform::pads()
}

/// Free bytes on the drive holding `path` (None if it cannot be told).
pub fn free_space(path: &std::path::Path) -> Option<u64> {
    platform::free_space(path)
}

#[cfg(windows)]
mod platform {
    use super::Gpu;
    use windows::Win32::Graphics::Direct3D::*;
    use windows::Win32::Graphics::Direct3D12::*;
    use windows::Win32::Graphics::Dxgi::*;
    use windows::Win32::System::Registry::*;
    use windows::Win32::System::SystemInformation::*;
    use windows::Win32::UI::Input::XboxController::*;
    use windows::core::*;

    pub fn gpu() -> Gpu {
        let mut gpu = Gpu::default();
        if let Err(e) = unsafe { query(&mut gpu) } {
            gpu.error = format!("{e}");
        }
        gpu
    }

    unsafe fn query(gpu: &mut Gpu) -> Result<()> {
        unsafe {
            let factory: IDXGIFactory6 = CreateDXGIFactory1()?;
            let adapter: IDXGIAdapter1 = factory.EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE)?;
            let desc = adapter.GetDesc1()?;
            let len = desc.Description.iter().position(|&c| c == 0).unwrap_or(desc.Description.len());
            gpu.name = String::from_utf16_lossy(&desc.Description[..len]);
            gpu.vendor_id = desc.VendorId;
            gpu.vram_mb = (desc.DedicatedVideoMemory / (1024 * 1024)) as u64;

            let mut device: Option<ID3D12Device> = None;
            D3D12CreateDevice(&adapter, D3D_FEATURE_LEVEL_11_0, &mut device)?;
            let device = device.ok_or_else(|| Error::from(windows::Win32::Foundation::E_FAIL))?;

            let levels = [
                D3D_FEATURE_LEVEL_12_2,
                D3D_FEATURE_LEVEL_12_1,
                D3D_FEATURE_LEVEL_12_0,
                D3D_FEATURE_LEVEL_11_1,
                D3D_FEATURE_LEVEL_11_0,
            ];
            let mut fl = D3D12_FEATURE_DATA_FEATURE_LEVELS {
                NumFeatureLevels: levels.len() as u32,
                pFeatureLevelsRequested: levels.as_ptr(),
                MaxSupportedFeatureLevel: D3D_FEATURE_LEVEL(0),
            };
            device.CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &mut fl as *mut _ as *mut _, size_of_val(&fl) as u32)?;
            gpu.feature_level = (fl.MaxSupportedFeatureLevel.0 as u32) >> 8;

            // The highest shader model this runtime knows: ask from 6.9 down.
            for sm in (0x60..=0x69).rev() {
                let mut data = D3D12_FEATURE_DATA_SHADER_MODEL { HighestShaderModel: D3D_SHADER_MODEL(sm) };
                if device
                    .CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &mut data as *mut _ as *mut _, size_of_val(&data) as u32)
                    .is_ok()
                {
                    gpu.shader_model = data.HighestShaderModel.0 as u32;
                    break;
                }
            }

            let mut o5 = D3D12_FEATURE_DATA_D3D12_OPTIONS5::default();
            if device
                .CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &mut o5 as *mut _ as *mut _, size_of_val(&o5) as u32)
                .is_ok()
            {
                gpu.dxr_tier = o5.RaytracingTier.0 as u32;
            }
            Ok(())
        }
    }

    pub fn ram_mb() -> u64 {
        let mut status = MEMORYSTATUSEX { dwLength: size_of::<MEMORYSTATUSEX>() as u32, ..Default::default() };
        match unsafe { GlobalMemoryStatusEx(&mut status) } {
            Ok(()) => status.ullTotalPhys / (1024 * 1024),
            Err(_) => 0,
        }
    }

    fn reg_string(name: PCWSTR) -> Option<String> {
        let mut buf = [0u16; 256];
        let mut bytes = (buf.len() * 2) as u32;
        let key = w!("SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion");
        let r = unsafe {
            RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ, None, Some(buf.as_mut_ptr().cast()), Some(&mut bytes))
        };
        if r.is_err() {
            return None;
        }
        let len = buf.iter().position(|&c| c == 0).unwrap_or(buf.len());
        Some(String::from_utf16_lossy(&buf[..len]))
    }

    /// ("Windows 11 25H2 (build 26200)", fine for the game)
    pub fn windows_version() -> (String, bool) {
        let build: u32 = reg_string(w!("CurrentBuildNumber")).and_then(|b| b.parse().ok()).unwrap_or(0);
        let display = reg_string(w!("DisplayVersion")).unwrap_or_default();
        // ProductName still says "Windows 10" on Windows 11; the build number tells them apart.
        let name = if build >= 22000 { "Windows 11" } else { "Windows 10" };
        // DirectStorage and the Agility SDK need Windows 10 1909 (build 18363) or newer.
        (format!("{name} {display} (build {build})"), build >= 18363)
    }

    pub fn free_space(path: &std::path::Path) -> Option<u64> {
        use std::os::windows::ffi::OsStrExt;
        use windows::Win32::Storage::FileSystem::GetDiskFreeSpaceExW;
        // The nearest folder that exists (the install folder may not be made yet).
        let mut at = path;
        while !at.exists() {
            at = at.parent()?;
        }
        let wide: Vec<u16> = at.as_os_str().encode_wide().chain([0]).collect();
        let mut free = 0u64;
        unsafe { GetDiskFreeSpaceExW(PCWSTR(wide.as_ptr()), Some(&mut free), None, None) }.ok()?;
        Some(free)
    }

    pub struct Pad {
        pub slot: u32,
        pub buttons: u16,
    }

    pub fn pads() -> Vec<Pad> {
        (0..XUSER_MAX_COUNT)
            .filter_map(|slot| {
                let mut state = XINPUT_STATE::default();
                (unsafe { XInputGetState(slot, &mut state) } == 0).then(|| Pad { slot, buttons: state.Gamepad.wButtons.0 })
            })
            .collect()
    }
}

#[cfg(not(windows))]
mod platform {
    use super::Gpu;
    use ash::vk;

    /// The first discrete GPU (else the first GPU) Vulkan lists: name, vendor, device-local
    /// memory, version and ray-query support. The loader is opened at run time
    /// (libvulkan.so.1); without it the row says so.
    pub fn gpu() -> Gpu {
        match query() {
            Ok(g) => g,
            Err(e) => Gpu { error: e, ..Default::default() },
        }
    }

    fn query() -> Result<Gpu, String> {
        let entry = unsafe { ash::Entry::load() }.map_err(|e| format!("no Vulkan loader: {e}"))?;
        let app = vk::ApplicationInfo::default().api_version(vk::make_api_version(0, 1, 3, 0));
        let instance = unsafe { entry.create_instance(&vk::InstanceCreateInfo::default().application_info(&app), None) }
            .map_err(|e| format!("vkCreateInstance: {e}"))?;
        let result = (|| {
            let devices = unsafe { instance.enumerate_physical_devices() }.map_err(|e| format!("no Vulkan GPU: {e}"))?;
            let props: Vec<_> = devices.iter().map(|&d| (d, unsafe { instance.get_physical_device_properties(d) })).collect();
            let (device, p) = props
                .iter()
                .find(|(_, p)| p.device_type == vk::PhysicalDeviceType::DISCRETE_GPU)
                .or_else(|| props.first())
                .copied()
                .ok_or_else(|| "no Vulkan GPU".to_string())?;
            let memory = unsafe { instance.get_physical_device_memory_properties(device) };
            let vram: u64 = memory.memory_heaps[..memory.memory_heap_count as usize]
                .iter()
                .filter(|h| h.flags.contains(vk::MemoryHeapFlags::DEVICE_LOCAL))
                .map(|h| h.size)
                .sum();
            let extensions = unsafe { instance.enumerate_device_extension_properties(device) }.unwrap_or_default();
            let has = |name: &std::ffi::CStr| extensions.iter().any(|e| e.extension_name_as_c_str().is_ok_and(|n| n == name));
            Ok(Gpu {
                name: p.device_name_as_c_str().map(|n| n.to_string_lossy().to_string()).unwrap_or_default(),
                vendor_id: p.vendor_id,
                vram_mb: vram >> 20,
                vulkan: p.api_version,
                ray_query: has(ash::khr::ray_query::NAME) && has(ash::khr::acceleration_structure::NAME),
                ..Default::default()
            })
        })();
        unsafe { instance.destroy_instance(None) };
        result
    }

    /// MemTotal from /proc/meminfo.
    pub fn ram_mb() -> u64 {
        std::fs::read_to_string("/proc/meminfo")
            .ok()
            .and_then(|t| t.lines().find(|l| l.starts_with("MemTotal:")).and_then(|l| l.split_whitespace().nth(1)?.parse::<u64>().ok()))
            .map_or(0, |kb| kb / 1024)
    }

    /// PRETTY_NAME from /etc/os-release (fine whatever it is).
    pub fn windows_version() -> (String, bool) {
        let name = std::fs::read_to_string("/etc/os-release")
            .ok()
            .and_then(|t| t.lines().find_map(|l| l.strip_prefix("PRETTY_NAME=").map(|v| v.trim_matches('"').to_string())))
            .unwrap_or_else(|| std::env::consts::OS.to_string());
        (name, true)
    }
    pub struct Pad {
        pub slot: u32,
        pub buttons: u16,
    }
    pub fn pads() -> Vec<Pad> {
        Vec::new()
    }
    /// What this user can still write on the drive that holds `path` (or its nearest folder that exists).
    pub fn free_space(path: &std::path::Path) -> Option<u64> {
        use std::os::unix::ffi::OsStrExt;
        let dir = path.ancestors().find(|p| p.exists())?;
        let name = std::ffi::CString::new(dir.as_os_str().as_bytes()).ok()?;
        let mut s: libc::statvfs = unsafe { std::mem::zeroed() };
        if unsafe { libc::statvfs(name.as_ptr(), &mut s) } != 0 {
            return None;
        }
        #[allow(clippy::unnecessary_cast)] // the fields are 32 bits wide on some systems
        Some(s.f_bavail as u64 * s.f_frsize as u64)
    }
}
