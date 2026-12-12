//! JSON Pointer (RFC 6901) edits that change one key and leave the rest of
//! the file alone, so the user's own settings survive Origami being removed.

use serde_json::{Map, Value};

use crate::error::{fail, Result};

fn tokens(pointer: &str) -> Result<Vec<String>> {
    if pointer.is_empty() || !pointer.starts_with('/') {
        return fail(format!(
            "{pointer:?}: a setting must be a JSON pointer such as /bar/id"
        ));
    }
    Ok(pointer[1..]
        .split('/')
        .map(|t| t.replace("~1", "/").replace("~0", "~"))
        .collect())
}

fn escape(token: &str) -> String {
    token.replace('~', "~0").replace('/', "~1")
}

/// Sets `pointer` to `value`, creating missing objects on the way. Returns the
/// pointers of the objects it created, so undoing can remove them again.
/// Array items can be replaced but not added.
pub fn set(doc: &mut Value, pointer: &str, value: Value) -> Result<Vec<String>> {
    let toks = tokens(pointer)?;
    let mut created = Vec::new();
    let mut here = String::new();
    let mut cur = doc;
    for (i, tok) in toks.iter().enumerate() {
        here.push('/');
        here.push_str(&escape(tok));
        if i + 1 == toks.len() {
            match cur {
                Value::Object(map) => {
                    map.insert(tok.clone(), value);
                }
                Value::Array(items) => {
                    match tok.parse::<usize>().ok().and_then(|n| items.get_mut(n)) {
                        Some(slot) => *slot = value,
                        None => return fail(format!("{pointer}: no item {tok} to replace")),
                    }
                }
                _ => return fail(format!("{pointer}: the parent is not an object or a list")),
            }
            return Ok(created);
        }
        cur = match cur {
            Value::Object(map) => {
                if !map.contains_key(tok) {
                    created.push(here.clone());
                }
                map.entry(tok.clone())
                    .or_insert_with(|| Value::Object(Map::new()))
            }
            Value::Array(items) => match tok.parse::<usize>().ok().and_then(|n| items.get_mut(n)) {
                Some(item) => item,
                None => return fail(format!("{pointer}: no item {tok}")),
            },
            _ => return fail(format!("{pointer}: {here} is not an object or a list")),
        };
    }
    unreachable!("tokens() never returns an empty list")
}

/// Removes the key at `pointer`, keeping the order of the keys around it.
pub fn remove(doc: &mut Value, pointer: &str) -> Option<Value> {
    let cut = pointer.rfind('/')?;
    let (parent, last) = (&pointer[..cut], &pointer[cut + 1..]);
    let last = last.replace("~1", "/").replace("~0", "~");
    match doc.pointer_mut(parent)? {
        Value::Object(map) => map.shift_remove(&last),
        _ => None,
    }
}

pub fn is_empty_object(v: Option<&Value>) -> bool {
    matches!(v, Some(Value::Object(m)) if m.is_empty())
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn set_creates_and_reports_parents() {
        let mut doc = json!({"bar": {"id": "x"}});
        let created = set(&mut doc, "/bar/island/style", json!("tide")).unwrap();
        assert_eq!(created, vec!["/bar/island"]);
        assert_eq!(
            doc,
            json!({"bar": {"id": "x", "island": {"style": "tide"}}})
        );
    }

    #[test]
    fn remove_keeps_key_order() {
        let mut doc: Value = serde_json::from_str(r#"{"a":1,"b":2,"c":3}"#).unwrap();
        remove(&mut doc, "/a");
        assert_eq!(serde_json::to_string(&doc).unwrap(), r#"{"b":2,"c":3}"#);
    }

    #[test]
    fn arrays_replace_only() {
        let mut doc = json!({"pinned": ["a", "b"]});
        set(&mut doc, "/pinned/1", json!("z")).unwrap();
        assert_eq!(doc, json!({"pinned": ["a", "z"]}));
        assert!(set(&mut doc, "/pinned/5", json!("q")).is_err());
    }

    #[test]
    fn escaped_tokens() {
        let mut doc = json!({});
        set(&mut doc, "/a~1b/c~0d", json!(1)).unwrap();
        assert_eq!(doc, json!({"a/b": {"c~d": 1}}));
        remove(&mut doc, "/a~1b/c~0d");
        assert_eq!(doc, json!({"a/b": {}}));
    }
}
