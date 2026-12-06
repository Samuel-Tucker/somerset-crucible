            Sequence wideTraffic;
            auto offer=rows(25,"migrant_genome"), mail=rows(25,"migrant_inbox");
            auto post=g.addComputeSet("post_migrant"),arrive=g.addComputeSet("admit_migrant");
            std::vector<Tensor> route;
            for(U t=0;t<Tiles;++t){
                auto p=place(post,"PackMigrant",t),a=place(arrive,"ReceiveMigrant",t);
                g.connect(p["state"],state[t]);g.connect(p["packet"],offer[t]);
                g.connect(a["state"],state[t]);g.connect(a["packet"],mail[t]);
                route.push_back(offer[t/Half*Half+(t+1)%Half].expand({0}));
            }
            wideTraffic.add(Execute(post));
            wideTraffic.add(Copy(concat(route),mail,false,"live_migrant_ring"));
            wideTraffic.add(Execute(arrive));
            Sequence optionalTraffic;optionalTraffic.add(traffic);optionalTraffic.add(wideTraffic);
            migrationEpoch.add(epoch);migrationEpoch.add(If(due,optionalTraffic,Sequence{}));
