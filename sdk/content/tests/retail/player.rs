use emi::{Archive, cue::CueTable, upload};
use psx_formats::{clut::Palette, sep::Package, vab::Bank, vram};

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

fn compare(bytes: &[u8], native: &[u32]) -> Result<()> {
    let archive = Archive::parse(bytes)?;
    let Some(mut rows) = native.strip_prefix(&[archive.version()]) else {
        return Err("archive version differs".into());
    };
    for (i, entry) in archive.entries().iter().enumerate() {
        let header = [
            u32::try_from(entry.offset)?,
            entry.size,
            entry.ram_ptr,
            entry.first4,
            u32::from(entry.file_type),
        ];
        let Some((len, rest)) = rows.strip_prefix(&header).and_then(|row| row.split_first()) else {
            return Err(format!("slot {i}: entry metadata differs").into());
        };
        let (actual, next) = rest
            .split_at_checked(*len as usize)
            .ok_or("short native row")?;
        rows = next;
        let payload = archive.payload(bytes, i)?;
        let mut expected = Vec::new();
        match entry.file_type {
            emi::TYPE_VRAM => {
                let d = upload::descriptor(entry.ram_ptr);
                let grid = vram::word_grid(payload, d)?;
                expected.extend([
                    d.x().into(),
                    d.y().into(),
                    grid.width as u32,
                    grid.height as u32,
                ]);
                expected.extend(grid.words.into_iter().map(u32::from));
            }
            // Player has a palette reader but no game-specific type-0 address map.
            0 if !actual.is_empty() => {
                let palette = Palette::decode(payload)?;
                expected.extend(palette.words().iter().copied().map(u32::from));
            }
            emi::TYPE_CUE => {
                for cue in CueTable::decode(payload)?.records() {
                    expected.extend(
                        [
                            cue.alias_bank,
                            cue.program,
                            cue.tone,
                            cue.group,
                            cue.layers,
                            cue.voice,
                            u8::from(cue.use_cue_volume),
                        ]
                        .map(u32::from),
                    );
                }
            }
            emi::TYPE_SEP => {
                for seq in Package::parse(payload)?.sequences {
                    expected.extend([
                        seq.seq_id.into(),
                        seq.resolution.into(),
                        seq.tempo_us,
                        seq.time_num.into(),
                        seq.time_den.into(),
                    ]);
                }
            }
            emi::TYPE_VAB_HEADER => {
                let body = archive
                    .entries()
                    .iter()
                    .position(|other| {
                        other.file_type == emi::TYPE_VAB_BODY && other.ram_ptr == entry.ram_ptr
                    })
                    .ok_or("missing bank body")?;
                let bank = Bank::parse(payload, archive.payload(bytes, body)?)?;
                expected.extend([
                    bank.id,
                    bank.file_size,
                    bank.declared_tones.into(),
                    bank.vag_count.into(),
                    bank.master_vol.into(),
                    bank.master_pan.into(),
                ]);
                expected.extend(bank.size_table.into_iter().map(u32::from));
            }
            _ => {}
        }
        if actual != expected {
            return Err(format!("slot {i}: type {} fields differ", entry.file_type).into());
        }
    }
    if !rows.is_empty() {
        return Err("extra native entries".into());
    }
    Ok(())
}

/// The C++ corpus test borrows both slices for this call.
#[unsafe(no_mangle)]
unsafe extern "C" fn content_compare_player(
    bytes: *const u8,
    size: usize,
    words: *const u32,
    len: usize,
) -> bool {
    let bytes = unsafe { std::slice::from_raw_parts(bytes, size) };
    let words = unsafe { std::slice::from_raw_parts(words, len) };
    if let Err(error) = compare(bytes, words) {
        eprintln!("{error}");
        return false;
    }
    true
}
