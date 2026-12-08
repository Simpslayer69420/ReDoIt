import { SimplePool } from 'nostr-tools/pool';
import type { Event } from 'nostr-tools/pure';
import type { Signer } from './auth';

const THREAD = 11; // NIP-7D thread
const pool = new SimplePool();

export function watchPosts(relays: string[], community: string, onPost: (e: Event) => void): () => void {
  const sub = pool.subscribeMany(relays, { kinds: [THREAD], '#t': [community], limit: 50 }, { onevent: onPost });
  return () => sub.close();
}

export async function publishPost(
  relays: string[], community: string, signer: Signer, title: string, body: string,
): Promise<number> {
  const event = await signer.sign({
    kind: THREAD,
    created_at: Math.floor(Date.now() / 1000),
    tags: [['title', title], ['t', community]],
    content: body,
  });
  const results = await Promise.allSettled(pool.publish(relays, event));
  const ok = results.filter(
    (r) => r.status === 'fulfilled' && !String(r.value).startsWith('connection failure'),
  ).length;
  if (ok === 0) throw new Error('No relay accepted the post');
  return ok;
}
