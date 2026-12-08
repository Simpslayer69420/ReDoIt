// A copy of the community's signed events, kept in this browser (IndexedDB).
import type { Event } from 'nostr-tools/pure';

const db = new Promise<IDBDatabase>((resolve, reject) => {
  const open = indexedDB.open('nostr-forum', 1);
  open.onupgradeneeded = () => open.result.createObjectStore('events', { keyPath: 'id' });
  open.onsuccess = () => resolve(open.result);
  open.onerror = () => reject(open.error);
});
db.catch(() => console.warn('Local backup is unavailable in this browser'));

export async function save(event: Event): Promise<void> {
  try {
    (await db).transaction('events', 'readwrite').objectStore('events').put(event);
  } catch {
    // The app still works without a backup.
  }
}

export async function allSaved(): Promise<Event[]> {
  try {
    const request = (await db).transaction('events').objectStore('events').getAll();
    return await new Promise((resolve, reject) => {
      request.onsuccess = () => resolve(request.result);
      request.onerror = () => reject(request.error);
    });
  } catch {
    return [];
  }
}
