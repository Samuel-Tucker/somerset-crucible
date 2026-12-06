    if(migration){
        struct Export { bool valid=false;std::array<U,24> inherited{}; };
        std::vector<Export> exports(Tiles);
        for(U src=0;src<Tiles;++src)for(U w=0;w<Workers;++w){
            auto &r=rows[src*Workers+w];
            if(r[Energy]<192||r[Shock]==1)continue;
            exports[src].valid=true;std::copy_n(r.begin(),24,exports[src].inherited.begin());break;
        }
        for(U dst=0;dst<Tiles;++dst){
            U src=dst+1;if(src==Half||src==Tiles)src-=Half;
            if(!exports[src].valid)continue;
            for(U w=0;w<Workers;++w){
                auto &r=rows[dst*Workers+w];
                if(!r[Energy]&&r[Reserve]>=192){
                    std::copy(exports[src].inherited.begin(),exports[src].inherited.end(),r.begin());
                    r[Energy]=192;r[Reserve]-=192;
                    r[Age]=r[Reg]=r[Receiver]=r[Progress]=r[Shadow]=0;++r[ChallEpoch];break;
                }
            }
        }
    }

