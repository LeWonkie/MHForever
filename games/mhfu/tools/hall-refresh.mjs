// Offline research model. No guest access, networking or runtime hooks.
// Callers must serialize events and provide validated, session-scoped revisions.
export class RefreshCoordinator {
  #peers = new Map();
  #active = null;
  #quarantined = false;

  join(peer, session, appearance) {
    if (this.#peers.has(peer)) throw Error('peer already present');
    this.#peers.set(peer, { session, applied: appearance, desired: appearance, revision: 0 });
  }

  leave(peer, session) {
    if (this.#peers.get(peer)?.session === session) this.#peers.delete(peer);
  }

  announce(peer, session, revision, appearance, eligible) {
    const p = this.#peers.get(peer);
    if (!p || p.session !== session || eligible !== true ||
        !Number.isSafeInteger(revision) || revision <= p.revision ||
        typeof appearance !== 'string' || !appearance) return false;
    p.revision = revision;
    p.desired = appearance;
    return true;
  }

  begin({ hallEnabled, frameBoundary, stagingFree }) {
    if (hallEnabled !== true || frameBoundary !== true || stagingFree !== true ||
        this.#active || this.#quarantined) return null;
    for (const [peer, p] of this.#peers) {
      if (p.applied === p.desired) continue;
      const token = Object.freeze({ peer, session: p.session, revision: p.revision, appearance: p.desired });
      this.#active = { token, owner: p };
      return token;
    }
    return null;
  }

  // Check again immediately before a hypothetical atomic native commit.
  canCommit(token, { hallEnabled, frameBoundary, stagingOwned }) {
    if (this.#active?.token !== token || hallEnabled !== true ||
        frameBoundary !== true || stagingOwned !== true) return false;
    const p = this.#peers.get(token.peer);
    return p === this.#active.owner && p.revision === token.revision;
  }

  // A failure must leave the original entity intact; otherwise quarantine staging.
  // A completed stale commit is a contract violation, not a successful refresh.
  finish(token, { committed, cleanupComplete, originalIntact }, context = {}) {
    if (this.#active?.token !== token) return false;
    const p = this.#peers.get(token.peer);
    const current = this.canCommit(token, context);
    this.#active = null;
    if (cleanupComplete !== true || (committed === true ? !current : originalIntact !== true)) {
      this.#quarantined = true;
      return false;
    }
    if (committed === true) p.applied = token.appearance;
    return true;
  }
}
