//! The game's achievements, read from the build folder's own `default_unpacked.xex` (its XDBF
//! resource, named after the title ID), and the active profile's unlocks,
//! `<profile>/saves/profile/<title id>/achievements.json`, which the game writes
//! (runtime/kernel/achievements.cpp). Layouts as the runtime's `Achievements::ParseXdbf`:
//! XenonUtils xdbf.h.

use std::collections::HashMap;
use std::path::Path;

#[derive(Clone, Debug, PartialEq)]
pub struct Achievement {
    pub id: u16,
    pub name: String,
    pub unlocked_desc: String,
    pub locked_desc: String,
    pub gamerscore: u16,
    /// FILETIME of the unlock (100 ns since 1601), 0 if not earned.
    pub unlocked: u64,
}

#[derive(Clone, Debug, Default)]
pub struct Summary {
    pub list: Vec<Achievement>,
}

impl Summary {
    pub fn earned(&self) -> usize {
        self.list.iter().filter(|a| a.unlocked != 0).count()
    }
    pub fn earned_score(&self) -> u32 {
        self.list.iter().filter(|a| a.unlocked != 0).map(|a| a.gamerscore as u32).sum()
    }
    pub fn total_score(&self) -> u32 {
        self.list.iter().map(|a| a.gamerscore as u32).sum()
    }
}

fn be16(d: &[u8], at: usize) -> Option<u16> {
    Some(u16::from_be_bytes(d.get(at..at + 2)?.try_into().ok()?))
}
fn be32(d: &[u8], at: usize) -> Option<u32> {
    Some(u32::from_be_bytes(d.get(at..at + 4)?.try_into().ok()?))
}
fn be64(d: &[u8], at: usize) -> Option<u64> {
    Some(u64::from_be_bytes(d.get(at..at + 8)?.try_into().ok()?))
}

/// A resource of an unpacked (uncompressed or basic-compressed, unencrypted) XEX: the bytes at
/// its virtual address in the image.
pub fn xex_resource<'a>(xex: &'a [u8], name: &str) -> Option<&'a [u8]> {
    if xex.get(0..4)? != b"XEX2" {
        return None;
    }
    let pe = be32(xex, 8)? as usize;
    let count = be32(xex, 20)? as usize;
    let mut headers = HashMap::new();
    for i in 0..count.min(256) {
        headers.insert(be32(xex, 24 + i * 8)?, be32(xex, 28 + i * 8)? as usize);
    }
    let base = *headers.get(&0x0001_0201)? as u64;
    let res = *headers.get(&0x0000_02FF)?;
    let res_size = be32(xex, res)? as usize;
    let (mut va, mut size) = (None, 0usize);
    for i in 0..res_size.saturating_sub(4) / 16 {
        let e = res + 4 + i * 16;
        let raw = xex.get(e..e + 8)?;
        let n: String = raw.iter().take_while(|&&b| b != 0).map(|&b| b as char).collect();
        if n == name {
            va = Some(be32(xex, e + 8)? as u64);
            size = be32(xex, e + 12)? as usize;
        }
    }
    let offset = va?.checked_sub(base)?;
    // File format info: u32 size, u16 encryption, u16 compression (0 none, 1 basic: blocks of
    // {u32 data, u32 zeros}; anything else cannot be read here).
    let ffi = *headers.get(&0x0000_03FF)?;
    let (encryption, compression) = (be16(xex, ffi + 4)?, be16(xex, ffi + 6)?);
    if encryption != 0 {
        return None;
    }
    let file = match compression {
        0 => pe as u64 + offset,
        1 => {
            let blocks = (be32(xex, ffi)? as usize).saturating_sub(8) / 8;
            let (mut image, mut at) = (0u64, pe as u64);
            let mut found = None;
            for i in 0..blocks {
                let data = be32(xex, ffi + 8 + i * 8)? as u64;
                let zeros = be32(xex, ffi + 12 + i * 8)? as u64;
                if offset >= image && offset + size as u64 <= image + data {
                    found = Some(at + offset - image);
                    break;
                }
                image += data + zeros;
                at += data;
            }
            found?
        }
        _ => return None,
    } as usize;
    xex.get(file..file + size)
}

/// The achievements of an XDBF/SPA blob, with the strings of `language` (1 English).
pub fn parse_xdbf(d: &[u8], language: u64) -> Option<Vec<Achievement>> {
    const XDBF: u32 = 0x5844_4246;
    const XSTR: u32 = 0x5853_5452;
    const XACH: u32 = 0x5841_4348;
    if be32(d, 0)? != XDBF {
        return None;
    }
    let (table_length, entry_count, free_length) = (be32(d, 8)? as usize, be32(d, 12)? as usize, be32(d, 16)? as usize);
    let content = 24 + table_length * 18 + free_length * 8;
    if entry_count > table_length || content > d.len() {
        return None;
    }
    let find = |ns: u16, id: u64| -> Option<&[u8]> {
        (0..entry_count).find_map(|i| {
            let e = 24 + i * 18;
            if be16(d, e)? != ns || be64(d, e + 2)? != id {
                return None;
            }
            let at = content + be32(d, e + 10)? as usize;
            d.get(at..at + be32(d, e + 14)? as usize)
        })
    };
    let table = find(3, language)?;
    if be32(table, 0)? != XSTR {
        return None;
    }
    let mut strings = HashMap::new();
    let mut at = 14;
    for _ in 0..be16(table, 12)? {
        let (Some(id), Some(len)) = (be16(table, at), be16(table, at + 2)) else { break };
        let Some(bytes) = table.get(at + 4..at + 4 + len as usize) else { break };
        // Some titles' names end in a newline in the string table: trimmed.
        strings.insert(id, String::from_utf8_lossy(bytes).trim().to_string());
        at += 4 + len as usize;
    }
    let text = |id: u16| strings.get(&id).cloned().unwrap_or_default();
    let list = find(1, XACH as u64)?;
    if be32(list, 0)? != XACH {
        return None;
    }
    let count = be16(list, 12)? as usize;
    let mut out = Vec::new();
    for i in 0..count {
        let e = 14 + i * 36;
        out.push(Achievement {
            id: be16(list, e)?,
            name: text(be16(list, e + 2)?),
            unlocked_desc: text(be16(list, e + 4)?),
            locked_desc: text(be16(list, e + 6)?),
            gamerscore: be16(list, e + 12)?,
            unlocked: 0,
        });
    }
    Some(out)
}

/// The unlocks in the game's achievements.json: each object's "id" and "unlocked" numbers.
pub fn parse_unlocks(json: &str) -> HashMap<u16, u64> {
    let number = |s: &str, key: &str| -> Option<u64> {
        let at = s.find(key)? + key.len();
        let digits: String = s[at..].trim_start().chars().take_while(|c| c.is_ascii_digit()).collect();
        digits.parse().ok()
    };
    json.split('{')
        .filter_map(|object| {
            let id = number(object, "\"id\":")?;
            let time = number(object, "\"unlocked\":")?;
            Some((u16::try_from(id).ok()?, time))
        })
        .filter(|&(_, t)| t != 0)
        .collect()
}

/// A title's achievements and the profile's unlocks; None when its xex is not in the build.
pub fn load(xex: &Path, title_id: &str, saves: &Path) -> Option<Summary> {
    let bytes = std::fs::read(xex).ok()?;
    let mut list = parse_xdbf(xex_resource(&bytes, title_id)?, 1)?;
    let unlocks = std::fs::read_to_string(saves.join("profile").join(title_id).join("achievements.json")).map(|t| parse_unlocks(&t)).unwrap_or_default();
    for a in &mut list {
        a.unlocked = unlocks.get(&a.id).copied().unwrap_or(0);
    }
    Some(Summary { list })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn xdbf() -> Vec<u8> {
        // Two entries: the English strings (namespace 3, id 1) and the XACH list (namespace 1).
        let mut strings = b"XSTR".to_vec();
        strings.extend([0, 0, 0, 1, 0, 0, 0, 0, 0, 3]);
        for (id, s) in [(1u16, "First Rain\n"), (2, "Leave the diner"), (3, "Dry Feet")] {
            strings.extend(id.to_be_bytes());
            strings.extend((s.len() as u16).to_be_bytes());
            strings.extend(s.as_bytes());
        }
        let mut list = b"XACH".to_vec();
        list.extend([0, 0, 0, 1, 0, 0, 0, 0, 0, 2]);
        for (id, name, desc, score) in [(12u16, 1u16, 2u16, 10u16), (13, 3, 0, 20)] {
            let mut e = vec![0u8; 36];
            e[0..2].copy_from_slice(&id.to_be_bytes());
            e[2..4].copy_from_slice(&name.to_be_bytes());
            e[4..6].copy_from_slice(&desc.to_be_bytes());
            e[12..14].copy_from_slice(&score.to_be_bytes());
            list.extend(e);
        }
        let mut d = b"XDBF".to_vec();
        d.extend([0, 1, 0, 0]);
        d.extend(2u32.to_be_bytes());
        d.extend(2u32.to_be_bytes());
        d.extend(0u32.to_be_bytes());
        d.extend(0u32.to_be_bytes());
        for (ns, id, offset, len) in [(3u16, 1u64, 0u32, strings.len() as u32), (1, 0x5841_4348, strings.len() as u32, list.len() as u32)] {
            d.extend(ns.to_be_bytes());
            d.extend(id.to_be_bytes());
            d.extend(offset.to_be_bytes());
            d.extend(len.to_be_bytes());
        }
        d.extend(strings);
        d.extend(list);
        d
    }

    #[test]
    fn xdbf_lists_and_unlocks() {
        let list = parse_xdbf(&xdbf(), 1).unwrap();
        assert_eq!(list.len(), 2);
        assert_eq!(list[0].name, "First Rain", "trailing newline trimmed");
        assert_eq!((list[0].id, list[0].gamerscore, list[0].unlocked_desc.as_str()), (12, 10, "Leave the diner"));
        assert_eq!((list[1].name.as_str(), list[1].gamerscore), ("Dry Feet", 20));
        assert!(parse_xdbf(&xdbf(), 2).is_none(), "no strings for that language");
        let unlocks = parse_unlocks(
            "{\n  \"title_id\": \"4B4E0823\",\n  \"achievements\": [\n    { \"id\": 12, \"name\": \"First Rain\", \"unlocked\": 133790000000000000, \"unlocked_utc\": \"x\" }\n  ]\n}\n",
        );
        assert_eq!(unlocks.get(&12), Some(&133_790_000_000_000_000));
        assert_eq!(unlocks.len(), 1);
        let s = Summary { list: list.into_iter().map(|mut a| { a.unlocked = unlocks.get(&a.id).copied().unwrap_or(0); a }).collect() };
        assert_eq!((s.earned(), s.earned_score(), s.total_score()), (1, 10, 30));
    }

    #[test]
    fn xex_resources_uncompressed_and_basic() {
        // An image of 0x3000 bytes at 0x82000000 holding a resource "4B4E0823" at +0x2010.
        let header = |compression: u16, blocks: &[(u32, u32)]| {
            let mut h = vec![0u8; 0x200];
            h[0..4].copy_from_slice(b"XEX2");
            h[8..12].copy_from_slice(&0x200u32.to_be_bytes());
            h[20..24].copy_from_slice(&3u32.to_be_bytes());
            for (i, (k, v)) in [(0x0001_0201u32, 0x8200_0000u32), (0x2FF, 0x100), (0x3FF, 0x140)].iter().enumerate() {
                h[24 + i * 8..28 + i * 8].copy_from_slice(&k.to_be_bytes());
                h[28 + i * 8..32 + i * 8].copy_from_slice(&v.to_be_bytes());
            }
            h[0x100..0x104].copy_from_slice(&20u32.to_be_bytes());
            h[0x104..0x10C].copy_from_slice(b"4B4E0823");
            h[0x10C..0x110].copy_from_slice(&0x8200_2010u32.to_be_bytes());
            h[0x110..0x114].copy_from_slice(&4u32.to_be_bytes());
            h[0x140..0x144].copy_from_slice(&(8 + 8 * blocks.len() as u32).to_be_bytes());
            h[0x146..0x148].copy_from_slice(&compression.to_be_bytes());
            for (i, (data, zeros)) in blocks.iter().enumerate() {
                h[0x148 + i * 8..0x14C + i * 8].copy_from_slice(&data.to_be_bytes());
                h[0x14C + i * 8..0x150 + i * 8].copy_from_slice(&zeros.to_be_bytes());
            }
            h
        };
        let mut plain = header(0, &[]);
        plain.extend(vec![0u8; 0x3000]);
        plain[0x200 + 0x2010..0x200 + 0x2014].copy_from_slice(b"XDBF");
        assert_eq!(xex_resource(&plain, "4B4E0823"), Some(&b"XDBF"[..]));
        assert_eq!(xex_resource(&plain, "4B4E0824"), None);
        // Basic: 0x1000 of data, 0x1000 of zeros left out, then 0x1000 of data.
        let mut basic = header(1, &[(0x1000, 0x1000), (0x1000, 0)]);
        basic.extend(vec![0u8; 0x2000]);
        basic[0x200 + 0x1010..0x200 + 0x1014].copy_from_slice(b"XDBF");
        assert_eq!(xex_resource(&basic, "4B4E0823"), Some(&b"XDBF"[..]));
    }

    /// The owner's own unpacked xex, when it is there (source/, git-ignored): docs/phase0.md.
    #[test]
    fn the_game_has_its_achievements() {
        let xex = Path::new(env!("CARGO_MANIFEST_DIR")).join("../source/downpour/default_unpacked.xex");
        if !xex.is_file() {
            eprintln!("no source/downpour/default_unpacked.xex: skipped");
            return;
        }
        let s = load(&xex, crate::manifest::GAME.title_id, Path::new("none")).unwrap();
        assert_eq!((s.list.len(), s.total_score(), s.earned()), (41, 1000, 0));
        assert!(s.list.iter().all(|a| !a.name.is_empty()));
    }
}
