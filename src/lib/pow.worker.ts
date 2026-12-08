// Runs off the main thread so mining does not freeze the page.
import { minePow } from 'nostr-tools/nip13';
import type { UnsignedEvent } from 'nostr-tools/pure';

self.onmessage = (e: MessageEvent<{ event: UnsignedEvent; difficulty: number }>) => {
  self.postMessage(minePow(e.data.event, e.data.difficulty));
};
