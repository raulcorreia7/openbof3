use bof3_emi::Archive;
use bof3_formats::{Format, RoundTrip, classify, vab};

fn id(format: Format) -> &'static str {
    match format {
        Format::VramUpload => "vram-upload",
        Format::ClutBlock => "clut",
        Format::VabHeader => "vab-header",
        Format::VabBody => "vab-body",
        Format::SepPackage => "sep",
        Format::CharacterSpritesLz77 => "packed-sprite",
        Format::CharacterSprites => "raw-sprite",
        Format::AreaMessageTable => "area-message",
        Format::AreaCellGrid => "area-cells",
        Format::AreaScriptTable => "area-script",
        Format::BattleScriptTable => "battle-script",
        Format::AreaActorDefsTable => "area-actors",
        Format::AreaEncounterTable => "area-encounters",
        Format::AreaMapBundle => "area-map",
        Format::AreaAuxWindow => "area-aux",
        Format::SharedResourceTable => "resources",
        Format::CueTable => "cues",
        Format::MagicScriptTable => "bmagic-script",
        Format::CodeImage => "code",
        Format::Reserve => "reserve",
        Format::Unclassified => "unclassified",
    }
}

fn compare(bytes: &[u8], native: &[u8]) -> Result<(), Box<dyn std::error::Error>> {
    let archive = Archive::parse(bytes)?;
    let mut rows = std::str::from_utf8(native)?.lines();
    for (i, entry) in archive.entries().iter().enumerate() {
        let payload = archive.payload(bytes, i)?;
        let format = classify(entry, payload);
        let description = format.describe();
        let expected = format!("{}/{}", id(format), description.asset_type);
        let actual = rows.next().ok_or("missing native entry")?;
        if expected != actual {
            return Err(format!("slot {i}: Rust {expected}, C++ {actual}").into());
        }
        match description.round_trip {
            RoundTrip::Payload(check) => check(entry, payload)?,
            RoundTrip::Bank if vab::is_header(entry) => {
                let body = bof3_emi::entry::vab_body_index(archive.entries(), i)?;
                vab::round_trip(payload, archive.payload(bytes, body)?)?;
            }
            RoundTrip::Bank | RoundTrip::None => {}
        }
    }
    if rows.next().is_some() {
        return Err("extra native entry".into());
    }
    Ok(())
}

/// Both buffers are borrowed from the C++ test for the duration of this call.
#[unsafe(no_mangle)]
unsafe extern "C" fn content_compare_entries(
    bytes: *const u8,
    size: usize,
    rows: *const u8,
    len: usize,
) -> bool {
    let bytes = unsafe { std::slice::from_raw_parts(bytes, size) };
    let rows = unsafe { std::slice::from_raw_parts(rows, len) };
    if let Err(error) = compare(bytes, rows) {
        eprintln!("{error}");
        return false;
    }
    true
}
