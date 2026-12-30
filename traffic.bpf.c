// SPDX-License-Identifier: GPL-3.0-only
// Each hook always passes traffic. Only socket group ID, direction and length are used.
#include <linux/bpf.h>
#include <bpf/bpf_helpers.h>
struct totals { __u64 rx,tx; };
struct {
    __uint(type,BPF_MAP_TYPE_HASH);
    __uint(max_entries,4096);
    __type(key,__u64);
    __type(value,struct totals);
} counters SEC(".maps");
struct {
    __uint(type,BPF_MAP_TYPE_ARRAY);
    __uint(max_entries,1);
    __type(key,__u32);
    __type(value,struct totals);
} overflow SEC(".maps");

static __always_inline int count(struct __sk_buff *skb,int out){
    __u64 id=bpf_skb_cgroup_id(skb);
    struct totals *t=bpf_map_lookup_elem(&counters,&id);
    if(!t){
        struct totals zero={};
        bpf_map_update_elem(&counters,&id,&zero,BPF_NOEXIST);
        t=bpf_map_lookup_elem(&counters,&id);
    }
    if(!t){
        __u32 first=0;
        t=bpf_map_lookup_elem(&overflow,&first);
    }
    if(t){
        if(out)__sync_fetch_and_add(&t->tx,skb->len);
        else __sync_fetch_and_add(&t->rx,skb->len);
    }
    return 1;
}
SEC("cgroup_skb/ingress") int desk_rx(struct __sk_buff *skb){return count(skb,0);}
SEC("cgroup_skb/egress") int desk_tx(struct __sk_buff *skb){return count(skb,1);}
char LICENSE[] SEC("license")="GPL";
