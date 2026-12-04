//! The syntax tree of one parsed command. Words are not copied: a [`Word`] is a range
//! of the source text, which is expanded again each time the command runs.

use alloc::rc::Rc;
use alloc::vec::Vec;
use core::cell::Cell;

#[derive(Clone, Copy, Default)]
pub struct Word {
    /// Offset of the first byte in the source text.
    pub start: usize,
    pub len: usize,
    /// Nonzero for a literal `NAME=` prefix: the length of NAME.
    pub name_len: usize,
}

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum RedirectOp {
    Read,
    Write,
    Clobber,
    Append,
    DupIn,
    DupOut,
    Heredoc,
}

/// Where a here-document's body lines (each ending in a newline) are in the source
/// text. The body follows the command that names it, so it is filled in after the
/// redirection itself has been parsed.
#[derive(Clone, Copy, Default)]
pub struct HeredocBody {
    pub start: usize,
    pub len: usize,
}

pub struct Redirect {
    pub op: RedirectOp,
    pub fd: i32,
    /// For a here-document: its delimiter word.
    pub operand: Word,
    pub body: Option<Rc<Cell<HeredocBody>>>,
    /// The delimiter was quoted: no expansion.
    pub body_literal: bool,
    /// `<<-`.
    pub strip_tabs: bool,
}

/// How a pipeline depends on the status of the one before it.
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Connector {
    Then,
    And,
    Or,
}

/// One pipeline of a list.
pub struct Pipeline {
    /// The stages.
    pub commands: Vec<Command>,
    pub connector: Connector,
    /// `! pipeline`.
    pub negated: bool,
    /// `&` ends the and-or list this pipeline ends.
    pub background: bool,
    /// Source text, for job listings.
    pub text: usize,
    pub text_end: usize,
}

/// An empty list stands for "no commands" (a comment line, an empty case body).
pub type List = Vec<Pipeline>;

pub struct CaseItem {
    pub patterns: Vec<Word>,
    /// May be empty.
    pub body: List,
}

pub enum Kind {
    /// `assignments` is the number of leading NAME=VALUE words.
    Simple { words: Vec<Word>, assignments: usize },
    Group(List),
    Subshell(List),
    /// `else_body` is empty when there is no else; an elif is an `If` nested as the
    /// only command of the else branch.
    If { condition: List, body: List, else_body: List },
    Loop { until: bool, condition: List, body: List },
    For { name: Word, has_in: bool, words: Vec<Word>, body: List },
    Case { subject: Word, items: Vec<CaseItem> },
    Function { name: Word, body: Rc<Command> },
}

pub struct Command {
    pub kind: Kind,
    pub redirects: Vec<Redirect>,
}

/// The elif nested in `command`'s else branch, unlinked from it.
fn take_elif(command: &mut Command) -> Option<Command> {
    if let Kind::If { else_body, .. } = &mut command.kind {
        let nested = else_body.len() == 1
            && else_body[0].commands.len() == 1
            && matches!(else_body[0].commands[0].kind, Kind::If { .. });
        if nested {
            return else_body.pop()?.commands.pop();
        }
    }
    None
}

impl Drop for Command {
    /// An elif chain is not bounded by the nesting limit and may be thousands of
    /// levels deep. It is unlinked in a loop here, so that dropping it does not
    /// recurse once per elif.
    fn drop(&mut self) {
        let mut next = take_elif(self);
        while let Some(mut command) = next {
            next = take_elif(&mut command);
        }
    }
}
