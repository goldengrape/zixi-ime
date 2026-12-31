#pragma once
#include "data.hpp"

namespace hl {
struct Trie {
    struct Node {
        u32 wid=0;
        float cost=0;
        bool leaf=true;
    };
    std::vector<Node> nodes{1};
    std::array<u32,ALPHABET> first{};
    struct Slot { u64 key=0; u32 node=0; };
    std::vector<Slot> table;
    u64 mask=0;
    u32 get(u32 n,u16 c) const {
        u64 k=(u64(n)<<CBITS)|c;
        size_t i=mix64(k)&mask;
        while(table[i].key && table[i].key!=k) i=(i+1)&mask;
        return table[i].node;
    }
    explicit Trie(const Lex& lex) {
        // Cannot have more edges than the sum of all the word lengths.
        size_t sum=0;
        for(auto& w:lex.words) sum+=std::max(0,int(w.len)-1);
        table.resize(std::bit_ceil(std::max<size_t>(1024,sum+sum/3)));
        mask=table.size()-1;
        for(u32 w=4;w<lex.words.size();++w) {
            auto& word=lex.words[w];
            u32 parent=0;
            for(size_t i=0;i<word.text.size();) {
                u16 c=char_id(read_cp(word.text,i));
                if(c==UNK) { parent=0; break; }
                u32* child;
                if(!parent) child=&first[c];
                else {
                    nodes[parent].leaf=false;
                    u64 k=(u64(parent)<<CBITS)|c;
                    size_t idx=mix64(k)&mask;
                    while(table[idx].key && table[idx].key!=k) idx=(idx+1)&mask;
                    table[idx].key=k;
                    child=&table[idx].node;
                }
                if(!*child) {
                    *child=nodes.size();
                    nodes.push_back({});
                }
                parent=*child;
            }
            if(parent) {
                nodes[parent].wid=w;
                nodes[parent].cost=word.cost();
            }
        }
        std::cerr<<"trie nodes "<<nodes.size()<<"\n";
    }
    // Forward Viterbi segmentation, and independent counts of all matching substrings.
    int segment(const u16* s,int n,u32* out,Totals* totals,bool chat) const {
        float cost[100];
        u32 last[100];
        u8 prev[100];
        std::fill_n(cost,n+1,1e9f); cost[0]=0;
        for(int i=0;i<n;++i) {
            u32 cur=first[s[i]];
            if(!cur || !nodes[cur].wid) {
                if(cost[i]+24<cost[i+1]) {
                    cost[i+1]=cost[i]+24; prev[i+1]=u8(i); last[i+1]=UNK;
                }
            }
            for(int j=i+1;cur;++j) {
                auto& node=nodes[cur];
                if(node.wid) {
                    Totals& t=totals[node.wid];
                    ++t.surface;
                    t.chat_surface+=chat;
                    float v=cost[i]+node.cost;
                    if(v<cost[j]) {
                        cost[j]=v; prev[j]=u8(i); last[j]=node.wid;
                    }
                }
                if(j==n || node.leaf) break;
                cur=get(cur,s[j]);
            }
        }
        int k=0;
        for(int cur=n;cur>0;cur=prev[cur]) out[k++]=last[cur];
        std::reverse(out,out+k);
        return k;
    }
};
} // namespace hl
