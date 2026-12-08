import { SimplePool } from 'nostr-tools/pool';
import type { Event, EventTemplate } from 'nostr-tools/pure';
import type { Signer } from './auth';

const THREAD = 11; // NIP-7D thread
const COMMENT = 1111; // NIP-22 comment
const pool = new SimplePool();

export function watchPosts(relays: string[], community: string, onPost: (e: Event) => void): () => void {
  const sub = pool.subscribeMany(relays, { kinds: [THREAD], '#t': [community], limit: 50 }, { onevent: onPost });
  return () => sub.close();
}

async function send(relays: string[], signer: Signer, template: Omit<EventTemplate, 'created_at'>): Promise<number> {
  const event = await signer.sign({ ...template, created_at: Math.floor(Date.now() / 1000) });
  const results = await Promise.allSettled(pool.publish(relays, event));
  const ok = results.filter(
    (r) => r.status === 'fulfilled' && !String(r.value).startsWith('connection failure'),
  ).length;
  if (ok === 0) throw new Error('No relay accepted it');
  return ok;
}

export function publishPost(
  relays: string[], community: string, signer: Signer, title: string, body: string,
): Promise<number> {
  return send(relays, signer, { kind: THREAD, tags: [['title', title], ['t', community]], content: body });
}

export function watchComments(relays: string[], postId: string, onComment: (e: Event) => void): () => void {
  const sub = pool.subscribeMany(relays, { kinds: [COMMENT], '#E': [postId] }, { onevent: onComment });
  return () => sub.close();
}

// Uppercase tags point at the post, lowercase tags at the thing being replied to.
export function publishComment(
  relays: string[], signer: Signer, post: Event, parent: Event, text: string,
): Promise<number> {
  return send(relays, signer, {
    kind: COMMENT,
    tags: [
      ['E', post.id, '', post.pubkey], ['K', String(post.kind)], ['P', post.pubkey],
      ['e', parent.id, '', parent.pubkey], ['k', String(parent.kind)], ['p', parent.pubkey],
    ],
    content: text,
  });
}
