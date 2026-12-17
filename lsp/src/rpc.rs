//! The messages of the language server protocol on a byte stream: each one
//! is a `Content-Length` header, a blank line, and a JSON-RPC body.
use serde_json::{Value, json};
use std::io::{self, BufRead, Write};

/// The next message of `input`; `None` at the end of the stream. A body
/// that is not JSON is the message `null`, which asks for nothing: the
/// stream is still whole after it, so the session goes on.
pub fn read_message(input: &mut impl BufRead) -> io::Result<Option<Value>> {
    let mut length = None;
    loop {
        let mut line = String::new();
        if input.read_line(&mut line)? == 0 {
            return Ok(None);
        }
        let line = line.trim_end();
        if line.is_empty() {
            break;
        }
        if let Some((name, value)) = line.split_once(':')
            && name.eq_ignore_ascii_case("content-length")
        {
            length = value.trim().parse::<usize>().ok();
        }
    }
    let length = length.ok_or_else(|| invalid("a message with no Content-Length"))?;
    let mut body = vec![0; length];
    input.read_exact(&mut body)?;
    Ok(Some(serde_json::from_slice(&body).unwrap_or(Value::Null)))
}

fn invalid(what: &str) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidData, what.to_owned())
}

/// Writes the message `body` to `output`.
pub fn write_message(output: &mut impl Write, body: &Value) -> io::Result<()> {
    write_body(output, &body.to_string())
}

/// Writes the message whose JSON text is `body` to `output`.
pub fn write_body(output: &mut impl Write, body: &str) -> io::Result<()> {
    write!(output, "Content-Length: {}\r\n\r\n{body}", body.len())?;
    output.flush()
}

/// The response to the request `id` whose result is the JSON text `result`,
/// as JSON text
pub fn response(id: &Value, result: &str) -> String {
    format!(r#"{{"jsonrpc":"2.0","id":{id},"result":{result}}}"#)
}

/// The error response to the request `id`, as JSON text
pub fn error_response(id: &Value, code: i64, message: &str) -> String {
    json!({"jsonrpc": "2.0", "id": id, "error": {"code": code, "message": message}}).to_string()
}

/// The notification `method` with `params`, as JSON text
pub fn notification(method: &str, params: &Value) -> String {
    json!({"jsonrpc": "2.0", "method": method, "params": params}).to_string()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_message_is_read_as_it_was_written() {
        let body = json!({"jsonrpc": "2.0", "method": "x", "params": {"t": "µ"}});
        let mut bytes = Vec::new();
        write_message(&mut bytes, &body).unwrap();
        write_message(&mut bytes, &body).unwrap();
        let mut input = io::Cursor::new(bytes);
        assert_eq!(read_message(&mut input).unwrap(), Some(body.clone()));
        assert_eq!(read_message(&mut input).unwrap(), Some(body));
        assert_eq!(read_message(&mut input).unwrap(), None);
    }

    #[test]
    fn a_body_that_is_not_json_is_passed_over() {
        // (a lone surrogate is not a text that JSON can hold)
        let bad = br#"{"x": "\ud800"}"#;
        let mut bytes = format!("Content-Length: {}\r\n\r\n", bad.len()).into_bytes();
        bytes.extend_from_slice(bad);
        let good = json!({"jsonrpc": "2.0", "method": "x"});
        write_message(&mut bytes, &good).unwrap();
        let mut input = io::Cursor::new(bytes);
        assert_eq!(read_message(&mut input).unwrap(), Some(Value::Null));
        assert_eq!(read_message(&mut input).unwrap(), Some(good));
    }

    #[test]
    fn a_response_is_written_as_json() {
        let text = response(&json!(7), r#"[{"a":1}]"#);
        let value: Value = serde_json::from_str(&text).unwrap();
        assert_eq!(
            value,
            json!({"jsonrpc": "2.0", "id": 7, "result": [{"a": 1}]})
        );
    }

    #[test]
    fn a_message_with_no_length_is_an_error() {
        let mut input = io::Cursor::new(b"X: 1\r\n\r\n{}".to_vec());
        assert!(read_message(&mut input).is_err());
    }
}
