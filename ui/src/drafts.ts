/**
 * Unsaved text of library scripts the editor has been pointed away from.
 *
 * Kept for as long as the window is open, and handed back when its script is opened
 * again. A draft is an edit of one particular file, so whoever replaces that file on
 * purpose has to `forget` it: otherwise the text that was replaced comes back as if it
 * were newer than what replaced it.
 */
export class Drafts {
  private readonly parked = new Map<string, { source: string; saved: string }>();

  /** Keeps what was typed. Text that says what its file says is not a draft. */
  park(type: string, source: string, saved: string): void {
    if (source !== saved) this.parked.set(type, { source, saved });
  }

  /** The draft for a script that has just been read, if there is one, and whether the
      file is still the one it was an edit of. It is the editor's from here on. */
  take(type: string, onDisk: string): { source: string; fileChanged: boolean } | undefined {
    const draft = this.parked.get(type);
    this.parked.delete(type);

    return draft && { source: draft.source, fileChanged: draft.saved !== onDisk };
  }

  forget(type: string): void {
    this.parked.delete(type);
  }
}

/** The window's. Shared because a library script is written from more than one place:
    the editor, and the dialog that names a new one. */
export const drafts = new Drafts();
