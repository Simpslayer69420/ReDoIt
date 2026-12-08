import { generateSecretKey, getPublicKey, finalizeEvent, type EventTemplate, type VerifiedEvent } from 'nostr-tools/pure';
import * as nip19 from 'nostr-tools/nip19';

declare global {
  interface Window {
    // NIP-07 browser extension
    nostr?: {
      getPublicKey(): Promise<string>;
      signEvent(e: EventTemplate): Promise<VerifiedEvent>;
    };
  }
}

export interface Signer {
  pubkey: string;
  sign(e: EventTemplate): Promise<VerifiedEvent>;
  backup?: string; // nsec, only for locally held keys
}

const STORE = 'nostr-forum:nsec';

function fromSecret(sk: Uint8Array): Signer {
  return {
    pubkey: getPublicKey(sk),
    sign: async (e) => finalizeEvent(e, sk),
    backup: nip19.nsecEncode(sk),
  };
}

export async function extensionSigner(): Promise<Signer> {
  const ext = window.nostr;
  if (!ext) throw new Error('No Nostr extension found');
  return { pubkey: await ext.getPublicKey(), sign: (e) => ext.signEvent(e) };
}

// The key is stored unencrypted: fine for a prototype, not for real users.
export function createKey(): Signer {
  const signer = fromSecret(generateSecretKey());
  localStorage.setItem(STORE, signer.backup!);
  return signer;
}

export function importKey(nsec: string): Signer {
  const decoded = nip19.decode(nsec.trim());
  if (decoded.type !== 'nsec') throw new Error('That is not an nsec key');
  const signer = fromSecret(decoded.data);
  localStorage.setItem(STORE, signer.backup!);
  return signer;
}

export function savedSigner(): Signer | null {
  const nsec = localStorage.getItem(STORE);
  return nsec ? importKey(nsec) : null;
}

export function forgetKey(): void {
  localStorage.removeItem(STORE);
}
