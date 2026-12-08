<script lang="ts">
  import { restore, type Decision } from './lib/forum';

  let { relays, decisions }: { relays: string[]; decisions: Map<string, Decision> } = $props();
  let status = $state('');
  let busy = $state(false);

  async function run() {
    busy = true;
    // Don't spread content that moderators have hidden.
    const hidden = new Set([...decisions].filter(([, d]) => d.hidden).map(([id]) => id));
    await restore(relays, hidden, (done, total, accepted) => {
      status = `Sent ${done} of ${total}, ${accepted} accepted`;
    });
    busy = false;
  }
</script>

<p>
  <button onclick={run} disabled={busy}>Restore to relays</button>
  <span role="status">{status}</span>
</p>
