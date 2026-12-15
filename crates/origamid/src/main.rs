//! The origamid command line.

use std::path::Path;
use std::process::ExitCode;

use std::sync::Arc;

use origamid::colors::{Colors, Mode};
use origamid::desktop::Desktop;
use origamid::made_themes::{MadeThemes, Source};
use origamid::theme_sources::ThemeSources;
use origamid::wallpapers::{Sort, Wallpapers};
use origamid::{compositor, host, service, Ctx, Error, Origami, Result, Session};

const USAGE: &str = "usage:
  origamid --detect | --version
  origamid session enable | disable
  origamid module list
  origamid module available          the modules Origami ships
  origamid module add <id>           install a shipped module
  origamid module sync [<id>]        follow changed settings
  origamid module reapply <id>       apply a module again, as its settings say now
  origamid module install <folder>
  origamid module enable <id>
  origamid module disable <id> [--dry-run]
  origamid module remove <id> [--dry-run]
  origamid log
  origamid compositor state | watch
  origamid compositor focus-window <id> | focus-workspace <id>
  origamid desktop uptime | themes
  origamid desktop set-theme <id>    apply an Omarchy theme, by folder name
  origamid desktop displays          the displays, as JSON
  origamid desktop set-display <name> mode|scale|rotation <value>
  origamid desktop arrange <name>=<x>x<y>...   place displays
  origamid shell check <GitHub URL or quoted command>
  origamid shell import <GitHub URL> <reviewed commit>
  origamid shell list                the custom shells, as JSON
  origamid shell install <id> [--got <package>...]   fetch the pinned commit and build it
  origamid shell start | stop | remove <id>
  origamid shell at-login <id> on|off
  origamid shell leftovers <id>      packages installed for it that nothing else needs
  origamid wallpaper search [<words>] [--sort top|latest|random|views|favourites] [--page <n>]
  origamid wallpaper set <id>        download a Wallhaven picture and make it the background
  origamid wallpaper saved | forget <id>
  origamid wallpaper account [set <username> (key on stdin) | clear]
  origamid wallpaper moving motionbgs|pexels [<words>]   find moving wallpapers
  origamid wallpaper moving-set motionbgs|pexels <id>     download one and make it the background
  origamid wallpaper pexels-key                           keep a Pexels API key (on stdin; empty forgets it)
  origamid wallpaper collections | collection <id>
  origamid colors status | sync | leftovers
  origamid colors set off|origami|everything [--got matugen]   wallpaper colours
  origamid serve [--address <dbus address>]   the D-Bus service
  origamid theme make collection:<id>:<name> | downloaded [--put-on]   a theme from wallpapers
  origamid theme made | forget <id>  the themes Origami made
  origamid migrate omagami [--dry-run]   bring an old Omagami setup's settings over
  origamid frame move left|right|up|down   move the focused frame through its display's zones
  origamid frame layouts | here            the snap layouts, and the frames on this workspace
  origamid frame put <layout> <zone> [<address>]   put a frame (the focused one) in a layout's zone
  origamid extras font|icons [set <name>]   the monospace font and icon set, through Omarchy
  origamid profile list | save <name> | load <name> | forget <name>   whole setups
  origamid login status | apply | remove   Origami's SDDM theme (where there's a login screen to theme)
  origamid liquid status | rebuild   Origami Liquid against the running Hyprland
  origamid theme catalog [words] [--hue blue] [--page N] [--refresh] [--from tinted|noctalia]
                     omarchytheme.com's themes, or a collection's palettes
  origamid theme install <slug> [--accept-warnings] | uninstall <slug>   with Omarchy
  origamid theme convert base16 <scheme.yaml>   a base16 scheme into an Omarchy theme
  origamid update status | check [--notify] | apply [--foreground] [--no-notify]   check and apply GitHub updates
  origamid apps list                 installed apps, Flatpaks and webapps, as JSON
  origamid uninstall [--keep-wallpapers] [--keep-themes] [--dry-run]   remove Origami and everything it changed";

fn json(value: &impl serde::Serialize) -> Result<()> {
    println!(
        "{}",
        serde_json::to_string_pretty(value).map_err(|e| Error(e.to_string()))?
    );
    Ok(())
}

fn print(lines: &[String], dry_run: bool) {
    if dry_run {
        println!("Would:");
    }
    if lines.is_empty() {
        println!("  nothing to change");
    }
    for line in lines {
        println!("  {line}");
    }
}

fn run(args: &[&str], dry_run: bool) -> Result<bool> {
    let open = || -> Result<Origami> { Origami::open(Ctx::from_env()?, Session::detect()) };
    if !matches!(
        args,
        ["session", _]
            | ["--detect"]
            | ["--version"]
            | ["uninstall", ..]
            | ["module", "list" | "available"]
            | ["update", ..]
            | ["log"]
    ) && origamid::session::disabled(&Ctx::from_env()?)
    {
        return Err(Error(
            "Origami is disabled. Open Origami to enable it.".into(),
        ));
    }
    match args {
        ["session", "disable"] => open()?.set_session(false)?,
        ["session", "enable"] => open()?.set_session(true)?,
        ["--detect"] => {
            println!("compositor={}", compositor::detect());
            println!("omarchy={}", host::detect().omarchy);
        }
        ["--version"] => println!("origamid {}", env!("CARGO_PKG_VERSION")),
        ["setting", "set", key, value] => {
            let ctx = Ctx::from_env()?;
            let path = ctx.config.join("settings.json");
            let mut doc: serde_json::Map<String, serde_json::Value> = std::fs::read(&path)
                .ok()
                .and_then(|b| serde_json::from_slice(&b).ok())
                .unwrap_or_default();
            let parsed = match *key {
                "bar.position" => match *value {
                    "top" | "bottom" | "left" | "right" => serde_json::json!(value),
                    _ => return Err(Error(format!("invalid bar.position: {value}"))),
                },
                "bar.style" => match *value {
                    "strip" | "floating" | "island" => serde_json::json!(value),
                    _ => return Err(Error(format!("invalid bar.style: {value}"))),
                },
                "bar.width" => {
                    let n: i64 = value
                        .parse()
                        .map_err(|_| Error(format!("invalid bar.width: {value}")))?;
                    serde_json::json!(n.clamp(15, 100))
                }
                "bar.thickness" => {
                    let n: i64 = value
                        .parse()
                        .map_err(|_| Error(format!("invalid bar.thickness: {value}")))?;
                    serde_json::json!(if n <= 0 { 0 } else { n.clamp(24, 80) })
                }
                "bar.gap" => {
                    let n: i64 = value
                        .parse()
                        .map_err(|_| Error(format!("invalid bar.gap: {value}")))?;
                    serde_json::json!(n.clamp(0, 24))
                }
                "bar.roundness" => {
                    let n: i64 = value
                        .parse()
                        .map_err(|_| Error(format!("invalid bar.roundness: {value}")))?;
                    serde_json::json!(n.clamp(0, 100))
                }
                "bar.islandOffset" => {
                    let n: i64 = value
                        .parse()
                        .map_err(|_| Error(format!("invalid bar.islandOffset: {value}")))?;
                    serde_json::json!(n.clamp(0, 100))
                }
                "bar.autohide" => {
                    let b = matches!(*value, "true" | "1" | "on");
                    serde_json::json!(b)
                }
                "glass.style" => match *value {
                    "frosted" | "clear" | "liquid" => serde_json::json!(value),
                    _ => return Err(Error(format!("invalid glass.style: {value}"))),
                },
                _ => return Err(Error(format!("unsupported setting key: {key}"))),
            };
            doc.insert((*key).to_string(), parsed);
            if let Some(parent) = path.parent() {
                std::fs::create_dir_all(parent).map_err(|e| Error(e.to_string()))?;
            }
            let mut bytes = serde_json::to_vec_pretty(&serde_json::Value::Object(doc))
                .map_err(|e| Error(e.to_string()))?;
            bytes.push(b'\n');
            origamid::fsx::write_atomic(&path, &bytes, 0o644)?;
            if *key == "bar.position" {
                let _ = open()?.sync(Some("origami.bar"));
            } else if *key == "glass.style" {
                let _ = open()?.sync(Some("origami.glass"));
            }
        }
        ["module", "list"] => {
            let o = open()?;
            if o.modules().is_empty() {
                println!("No modules installed.");
            }
            for m in o.modules() {
                println!(
                    "{:<28} {:<10} {:<4} {}",
                    m.id,
                    m.version,
                    if m.enabled { "on" } else { "off" },
                    m.name
                );
            }
        }
        ["module", "available"] => {
            for m in open()?.offered() {
                let state = if m.enabled {
                    "on"
                } else if m.installed {
                    "off"
                } else if m.fits {
                    ""
                } else {
                    "doesn't fit here"
                };
                println!("{:<24} {:<10} {} {}", m.id, m.version, m.name, state);
            }
        }
        ["module", "add", id] => print(&open()?.add(id)?, false),
        ["module", "sync"] => print(&open()?.sync(None)?, false),
        ["module", "sync", id] => print(&open()?.sync(Some(id))?, false),
        ["module", "reapply", id] => print(&open()?.reapply(id)?, false),
        ["module", "install", dir] => print(&open()?.install(Path::new(dir))?, false),
        ["module", "enable", id] => print(&open()?.enable(id)?, false),
        ["module", "disable", id] => print(&open()?.disable(id, dry_run)?, dry_run),
        ["module", "remove", id] => print(&open()?.remove(id, dry_run)?, dry_run),
        ["log"] => {
            let o = open()?;
            let entries = &o.store().ledger.entries;
            if entries.is_empty() {
                println!("The change log is empty.");
            }
            for e in entries {
                println!(
                    "{:>4}  {:<24} undo: {}",
                    e.id,
                    e.module,
                    o.store().describe(e)
                );
            }
        }
        ["compositor", "state"] => {
            let state = compositor::backend()?.state()?;
            println!(
                "{}",
                serde_json::to_string_pretty(&state).map_err(origamid::Error::from)?
            );
        }
        ["compositor", "watch"] => compositor::backend()?.watch(&mut |topics| {
            let names: Vec<&str> = topics.iter().map(|t| t.as_str()).collect();
            println!("changed: {}", names.join(" "));
        })?,
        ["compositor", "focus-window", id] => compositor::backend()?.focus_window(id)?,
        ["compositor", "focus-workspace", id] => compositor::backend()?.focus_workspace(id)?,
        ["serve"] => service::serve(Arc::from(compositor::backend()?), Desktop::from_env(), None)?,
        ["serve", "--address", address] => service::serve(
            Arc::from(compositor::backend()?),
            Desktop::from_env(),
            Some(address),
        )?,
        ["desktop", "uptime"] => println!("{}", Desktop::from_env().uptime()?),
        ["desktop", "themes"] => {
            let themes = Desktop::from_env().themes()?;
            println!(
                "{}",
                serde_json::to_string_pretty(&themes).map_err(|e| Error(e.to_string()))?
            );
        }
        ["desktop", "set-theme", id] => Desktop::from_env().set_theme(id)?,
        ["desktop", "displays"] => {
            let displays = Desktop::from_env().displays()?;
            println!(
                "{}",
                serde_json::to_string_pretty(&displays).map_err(|e| Error(e.to_string()))?
            );
        }
        ["desktop", "set-display", name, what, value] => Desktop::from_env().set_display(
            name,
            origamid::desktop::DisplayPart::parse(what)?,
            value,
        )?,
        ["desktop", "arrange", places @ ..] if !places.is_empty() => {
            Desktop::from_env().arrange_displays(&places.join(" "))?
        }
        ["shell","check",input]=>println!("{}",origamid::shells::check(input)?),
        ["shell","import",input,hash]=>print(&open()?.import_shell(input,hash)?,false),
        ["shell", "list"] => {
            let o = open()?;
            println!(
                "{}",
                serde_json::to_string_pretty(&o.shells()).map_err(|e| Error(e.to_string()))?
            );
        }
        ["shell", "install", id, rest @ ..] => {
            let got: Vec<String> = match rest {
                [] => Vec::new(),
                ["--got", list @ ..] => list.iter().map(|s| s.to_string()).collect(),
                _ => return Ok(false),
            };
            print(&open()?.shell_install(id, &got)?, false)
        }
        ["shell", "start", id] => print(&open()?.shell_start(id)?, false),
        ["shell", "stop", id] => print(&open()?.shell_stop(id)?, false),
        ["shell", "remove", id] => print(&open()?.shell_remove(id)?, false),
        ["shell", "at-login", id, on @ ("on" | "off")] => {
            print(&open()?.shell_at_login(id, *on == "on")?, false)
        }
        ["shell", "leftovers", id] => {
            for p in open()?.shell_leftover_packages(id) {
                println!("{p}");
            }
        }
        ["uninstall"] => print(&open()?.uninstall(dry_run)?, dry_run),
        ["uninstall", flags @ ..]
            if flags
                .iter()
                .all(|f| *f == "--keep-wallpapers" || *f == "--keep-themes") =>
        {
            print(
                &open()?.uninstall_keeping_all(
                    dry_run,
                    flags.contains(&"--keep-wallpapers"),
                    flags.contains(&"--keep-themes"),
                )?,
                dry_run,
            )
        }
        ["theme", "make", source, rest @ ..] if rest.is_empty() || rest == ["--put-on"] => {
            println!(
                "{}",
                MadeThemes::from_env()?.make(&Source::parse(source)?, !rest.is_empty())?
            )
        }
        ["theme", "catalog", rest @ ..] => {
            let mut query = Vec::new();
            let (mut hue, mut page, mut refresh) = (String::new(), 1, false);
            let mut from = String::new();
            let mut it = rest.iter();
            while let Some(a) = it.next() {
                match *a {
                    "--hue" => hue = it.next().map(|s| s.to_string()).unwrap_or_default(),
                    "--page" => page = it.next().and_then(|p| p.parse().ok()).unwrap_or(1),
                    "--refresh" => refresh = true,
                    "--from" => from = it.next().map(|s| s.to_string()).unwrap_or_default(),
                    w => query.push(w),
                }
            }
            if from.is_empty() {
                json(&ThemeSources::from_env()?.catalog(&query.join(" "), &hue, page, refresh)?)?
            } else {
                let source = origamid::palettes::Source::parse(&from)?;
                json(&origamid::palettes::Palettes::from_env()?.catalog(
                    source,
                    &query.join(" "),
                    &hue,
                    page,
                    refresh,
                )?)?
            }
        }
        ["theme", "install", slug] if origamid::palettes::is_palette(slug) => {
            println!(
                "{}",
                origamid::palettes::Palettes::from_env()?.install(slug)?
            )
        }
        ["theme", "uninstall", slug] if origamid::palettes::is_palette(slug) => {
            origamid::palettes::Palettes::from_env()?.remove(slug)?
        }
        ["theme", "install", slug, rest @ ..]
            if rest.is_empty() || rest == ["--accept-warnings"] =>
        {
            println!(
                "{}",
                ThemeSources::from_env()?.install(slug, !rest.is_empty())?
            )
        }
        ["theme", "uninstall", slug] => ThemeSources::from_env()?.remove(slug)?,
        ["theme", "convert", "base16", file] => println!(
            "{}",
            ThemeSources::from_env()?.convert_base16(std::path::Path::new(file))?
        ),
        ["migrate", "omagami"] => print(
            &origamid::migrate::Migration::from_env()?.run(dry_run)?,
            dry_run,
        ),
        ["frame", "move", dir] => {
            let dir = origamid::organiser::Dir::parse(dir)?;
            origamid::organiser::move_focused(&origamid::organiser::saved_settings(), dir)?;
        }
        ["extras", kind] => json(&origamid::extras::choice(
            &origamid::desktop::Desktop::from_env(),
            origamid::extras::Kind::parse(kind)?,
        )?)?,
        ["extras", kind, "set", name @ ..] => origamid::extras::set(
            &origamid::desktop::Desktop::from_env(),
            origamid::extras::Kind::parse(kind)?,
            &name.join(" "),
        )?,
        ["profile", "list"] => json(&origamid::extras::Profiles::from_env()?.list())?,
        ["profile", "save", name @ ..] => {
            let on = origamid::extras::modules_on(&origamid::module::Origami::open_env()?);
            let f = origamid::extras::Profiles::from_env()?.save(&name.join(" "), on)?;
            println!("{}", f.display())
        }
        ["profile", "load", name @ ..] => {
            let (p, mut report) = origamid::extras::Profiles::from_env()?.load(&name.join(" "))?;
            let mut o = origamid::module::Origami::open_env()?;
            report.extend(origamid::extras::apply_modules(&mut o, &p.modules)?);
            print(&report, false)
        }
        ["profile", "forget", name @ ..] => {
            origamid::extras::Profiles::from_env()?.forget(&name.join(" "))?
        }
        ["frame", "put", layout, zone, rest @ ..] => {
            let zone: usize = zone
                .parse()
                .map_err(|_| origamid::error::Error(format!("{zone:?} isn't a zone number")))?;
            origamid::organiser::put(
                &origamid::organiser::saved_settings(),
                layout,
                zone,
                rest.first().copied(),
            )?
        }
        ["frame", "here"] => json(&origamid::organiser::frames_here()?)?,
        ["frame", "layouts"] => json(&origamid::organiser::layouts_for(
            origamid::organiser::focused_display().as_deref(),
            &origamid::organiser::customs(),
        ))?,
        ["frame", "group", "save", layout, frames @ ..] => {
            let mut parsed = Vec::new();
            for f in frames {
                let (zone, address) = f
                    .split_once('=')
                    .ok_or_else(|| origamid::error::Error(format!("{f:?} isn't ZONE=ADDRESS")))?;
                let zone: usize = zone
                    .parse()
                    .map_err(|_| origamid::error::Error(format!("{zone:?} isn't a zone number")))?;
                parsed.push((zone, address.to_string()));
            }
            origamid::organiser::save_group(layout, &parsed)?
        }
        ["frame", "group", "restore", rest @ ..] if rest.len() <= 1 => {
            let n = origamid::organiser::restore_group_for(
                &origamid::organiser::saved_settings(),
                rest.first().copied(),
            )?;
            println!("{n}")
        }
        ["login", "status"] => json(&origamid::login::status())?,
        ["login", "apply"] => origamid::login::apply(&origamid::ctx::Ctx::from_env()?)?,
        ["login", "remove"] => origamid::login::remove()?,
        ["shortcuts", "list"] => json(&origamid::shortcuts::Shortcuts::from_env()?.list())?,
        ["shortcuts", "reset"] => {
            let (own, desk) = origamid::shortcuts::Shortcuts::from_env()?.reset_all()?;
            if own {
                let _ = open()?.sync(Some("origami.organiser"));
            }
            if desk {
                origamid::shortcuts::reload_hyprland();
            }
        }
        ["shortcuts", "capture", on @ ("on" | "off")] => origamid::shortcuts::capture(*on == "on")?,
        ["liquid", "status"] => json(&origamid::liquid::Liquid::from_env()?.status())?,
        ["liquid", "rebuild"] => print(&origamid::liquid::rebuild_and_reapply()?, false),
        ["theme", "made"] => json(&MadeThemes::from_env()?.list())?,
        ["theme", "forget", id] => MadeThemes::from_env()?.forget(id)?,
        ["wallpaper", "search", rest @ ..] => {
            let mut query = Vec::new();
            let (mut sort, mut page) = (Sort::Top, 1);
            let mut it = rest.iter();
            while let Some(a) = it.next() {
                match *a {
                    "--sort" => {
                        sort = Sort::parse(
                            it.next()
                                .ok_or_else(|| Error("--sort needs a value".into()))?,
                        )?
                    }
                    "--page" => {
                        page = it
                            .next()
                            .and_then(|p| p.parse().ok())
                            .ok_or_else(|| Error("--page needs a number".into()))?
                    }
                    word => query.push(word),
                }
            }
            json(&Wallpapers::from_env()?.search(&query.join(" "), sort, page, None)?)?
        }
        ["wallpaper", "set", id] => println!("{}", Wallpapers::from_env()?.set(id)?.display()),
        ["colors", "status"] => json(&Colors::from_env()?.status())?,
        ["colors", "set", mode, rest @ ..] => {
            let got: Vec<String> = match rest {
                [] => Vec::new(),
                ["--got", list @ ..] => list.iter().map(|s| s.to_string()).collect(),
                _ => return Ok(false),
            };
            print(
                &Colors::from_env()?.set_mode(Mode::parse(mode)?, &got)?,
                false,
            )
        }
        ["colors", "sync"] => print(&Colors::from_env()?.sync(true)?, false),
        ["colors", "leftovers"] => {
            for p in Colors::from_env()?.leftovers() {
                println!("{p}");
            }
        }
        ["wallpaper", "moving", provider, words @ ..] => {
            let p = origamid::moving::Provider::parse(provider)?;
            json(&origamid::moving::Moving::from_env()?.search(p, &words.join(" "), 1)?)?
        }
        ["wallpaper", "moving-set", provider, id] => {
            let p = origamid::moving::Provider::parse(provider)?;
            println!(
                "{}",
                origamid::moving::Moving::from_env()?.set(p, id)?.display()
            )
        }
        ["wallpaper", "pexels-key"] => {
            let mut key = String::new();
            std::io::stdin().read_line(&mut key)?;
            origamid::moving::Moving::from_env()?.set_pexels_key(&key)?
        }
        ["wallpaper", "saved"] => json(&Wallpapers::from_env()?.saved())?,
        ["wallpaper", "forget", id] => Wallpapers::from_env()?.forget(id)?,
        ["wallpaper", "collections"] => json(&Wallpapers::from_env()?.collections()?)?,
        ["wallpaper", "collection", id] => json(
            &Wallpapers::from_env()?.collection(
                id.parse()
                    .map_err(|_| Error("a collection is a number".into()))?,
                1,
            )?,
        )?,
        ["wallpaper", "account"] => json(&Wallpapers::from_env()?.account_info())?,
        ["wallpaper", "account", "set", username] => {
            // The key comes on standard input, so it isn't in the shell's history.
            let mut key = String::new();
            std::io::stdin().read_line(&mut key)?;
            Wallpapers::from_env()?.set_account(username, &key)?
        }
        ["wallpaper", "account", "clear"] => Wallpapers::from_env()?.set_account("", "")?,
        ["update", "status"] => json(&origamid::updater::Updater::from_env()?.status())?,
        ["update", "check", rest @ ..] => {
            let mut notify = false;
            for arg in rest {
                match *arg {
                    "--notify" => notify = true,
                    _ => return Ok(false),
                }
            }
            if notify {
                // Route through the running daemon so clicking "Update now" on
                // the notification is caught by its ActionInvoked listener.
                let via_bus = zbus::block_on(async {
                    let conn = zbus::Connection::session().await.ok()?;
                    let proxy = zbus::Proxy::new(
                        &conn,
                        origamid::service::BUS_NAME,
                        origamid::service::PATH,
                        "io.github.shaddickdev.Origami.Updates1",
                    )
                    .await
                    .ok()?;
                    proxy.call::<_, _, String>("Check", &(true,)).await.ok()
                });
                if let Some(raw) = via_bus {
                    println!("{raw}");
                    return Ok(true);
                }
            }
            let u = origamid::updater::Updater::from_env()?;
            let st = u.check()?;
            if notify && st.available {
                let id = std::sync::Arc::new(std::sync::Mutex::new(0u32));
                if origamid::updater::notify_once(&st, &id).is_ok() {
                    let _ = u.mark_notified(&st.latest_commit);
                }
            }
            json(&st)?;
        }
        ["update", "apply", rest @ ..] => {
            let mut foreground = false;
            let mut notify = true;
            for arg in rest {
                match *arg {
                    "--foreground" => foreground = true,
                    "--no-notify" => notify = false,
                    _ => return Ok(false),
                }
            }
            let u = origamid::updater::Updater::from_env()?;
            if foreground {
                u.apply_foreground(notify)?;
            } else {
                println!("{}", u.spawn_apply(notify)?);
            }
        }
        ["apps", "list"] => {
            let ctx = Ctx::from_env()?;
            json(&origamid::app_manager::list_apps(&ctx.home))?;
        }
        #[cfg(feature = "dev-ai")]
        ["ai", "models"] => {
            json(&origamid::ai_dev::list_models())?;
        }
        #[cfg(feature = "dev-ai")]
        ["ai", "context"] => {
            let ctx = Ctx::from_env()?;
            json(&origamid::ai_dev::build_context(&ctx, true, true))?;
        }
        #[cfg(feature = "dev-ai")]
        ["ai", "push-main", rest @ ..] => {
            let ctx = Ctx::from_env()?;
            let hint = rest.join(" ");
            let report = origamid::ai_dev::push_origami_main(&ctx, &hint, &|line| {
                eprintln!("{line}");
            });
            if !report.ok {
                return Err(Error(if report.error.is_empty() {
                    "Push to main failed".into()
                } else {
                    report.error
                }));
            }
            println!("{}", report.summary);
        }
        _ => return Ok(false),
    }
    Ok(true)
}

fn supports_dry_run(args: &[&str]) -> bool {
    matches!(
        args,
        ["module", "disable", _]
            | ["module", "remove", _]
            | ["uninstall", ..]
            | ["migrate", "omagami"]
    )
}

fn main() -> ExitCode {
    let raw: Vec<String> = std::env::args().skip(1).collect();
    let dry_run = raw.iter().any(|a| a == "--dry-run");
    let args: Vec<&str> = raw
        .iter()
        .map(String::as_str)
        .filter(|a| *a != "--dry-run")
        .collect();
    if dry_run && !supports_dry_run(&args) {
        eprintln!("origamid: --dry-run is only supported for module disable/remove, uninstall, and migrate omagami");
        return ExitCode::from(2);
    }
    match run(&args, dry_run) {
        Ok(true) => ExitCode::SUCCESS,
        Ok(false) => {
            eprintln!("{USAGE}");
            ExitCode::from(2)
        }
        Err(e) => {
            eprintln!("origamid: {e}");
            ExitCode::FAILURE
        }
    }
}
