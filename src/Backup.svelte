<script lang="ts">
  import { restore } from './lib/forum';

  let { relays, communities }: { relays: string[]; communities: Record<string, string[]> } = $props();
  let status = $state('');
  let busy = $state(false);

  async function run() {
    busy = true;
    await restore(relays, communities, (done, total, accepted) => {
      status = `Sent ${done} of ${total}, ${accepted} accepted`;
    });
    busy = false;
  }
</script>

<p>
  <button onclick={run} disabled={busy}>Restore to relays</button>
  <span role="status">{status}</span>
</p>
