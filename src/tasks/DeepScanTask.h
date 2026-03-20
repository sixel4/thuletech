/*
 * DeepScanTask.h — Deep Scan vehicular completo
 * NOTA: Este archivo se incluye INLINE dentro de handleTask() en main.cpp
 *       Tiene acceso directo a: webBridge, canDriver, vFinger, udsClient, vehicleDB, gmLookup, etc.
 */

// ── Fase 1: Captura pasiva (10s) ──
{
    webBridge.wsLog("info", "[DEEP] === FASE 1/5: Captura pasiva 10s ===");
    webBridge.wsTaskProgress(3, "Escuchando bus...");
    webBridge.wsFlush();
    vFinger->scan(10000);
    auto &ids = vFinger->getObservedIDs();
    webBridge.wsLogf("info", "[DEEP] %d IDs unicos en bus", (int)ids.size());
    if (webBridge.taskShouldAbort()) {
        webBridge.wsTaskComplete(false, "Cancelado"); return;
    }

    // ── Fase 2: ECU Discovery (standard + extended) ──
    webBridge.wsLog("info", "[DEEP] === FASE 2/5: Descubrimiento ECUs ===");
    webBridge.wsTaskProgress(12, "Buscando ECUs...");
    webBridge.wsFlush();
    uint8_t ecuCount = vFinger->scanECUs(0x7E0, 0x7EF);
    for (uint32_t gm = 0x610; gm <= 0x6F0; gm += 0x10) {
        if (webBridge.taskShouldAbort()) break;
        vFinger->scanECUs(gm, gm);
    }
    ecuCount = vFinger->getDetectedECUCount();
    webBridge.wsLogf("info", "[DEEP] %d ECUs totales encontradas", ecuCount);
    if (webBridge.taskShouldAbort()) {
        webBridge.wsTaskComplete(false, "Cancelado"); return;
    }

    // ── Fase 3: UDS Deep Interrogation per ECU ──
    webBridge.wsLog("info", "[DEEP] === FASE 3/5: Interrogacion UDS profunda ===");
    webBridge.wsTaskProgress(22, "Analizando ECUs...");
    webBridge.wsFlush();

    struct DIDDef { uint16_t did; const char *name; };
    DIDDef stdDIDs[] = {
        {0xF190,"VIN"},{0xF187,"PartNumber"},{0xF191,"HW_Number"},{0xF193,"SW_Number"},
        {0xF195,"SW_Version"},{0xF18A,"Supplier"},{0xF197,"SystemName"},{0xF180,"BootSW"},
        {0xF188,"CalibrationID"},{0xF18C,"SerialNumber"},{0xF186,"ActiveSession"},
    };
    const uint8_t numDIDs = 11;

    struct SvcProbe { uint8_t svc; const char *name; };
    SvcProbe probes[] = {
        {0x10,"DiagSession"},{0x19,"ReadDTC"},{0x22,"ReadDID"},{0x27,"Security"},
        {0x2E,"WriteDID"},{0x2F,"IOControl"},{0x31,"Routine"},{0x01,"OBD_Current"},{0x09,"OBD_VehInfo"},
    };
    const uint8_t numProbes = 9;

    String ecuJson = "[";
    auto &ecus = vFinger->getDetectedECUs();
    String globalVIN = "";

    for (size_t ei = 0; ei < ecus.size(); ei++) {
        if (webBridge.taskShouldAbort()) break;
        auto &ecu = ecus[ei];
        uint32_t txId = ecu.diag_id & 0x7FF;
        uint32_t rxId = ecu.arb_id & 0x7FF;
        if (txId == 0x7DF) txId = rxId - 8;

        webBridge.wsLogf("info", "[DEEP] ECU %d/%d: %s (TX:0x%03X RX:0x%03X)", (int)ei+1, (int)ecus.size(), ecu.name, txId, rxId);
        webBridge.wsFlush();

        udsClient->setTxRxIDs(txId, rxId);
        udsClient->setTimeout(2500);
        bool extOK = udsClient->diagnosticSessionControl(UDS_SESSION_EXTENDED);
        delay(50);

        // ── Service probing ──
        String svcList = "[";
        int svcFound = 0;
        for (uint8_t p = 0; p < numProbes; p++) {
            uint8_t req[8] = {0x55,0x55,0x55,0x55,0x55,0x55,0x55,0x55};
            switch(probes[p].svc) {
                case 0x10: req[0]=0x02;req[1]=0x10;req[2]=0x01; break;
                case 0x19: req[0]=0x03;req[1]=0x19;req[2]=0x02;req[3]=0xFF; break;
                case 0x22: req[0]=0x03;req[1]=0x22;req[2]=0xF1;req[3]=0x90; break;
                case 0x27: req[0]=0x02;req[1]=0x27;req[2]=0x01; break;
                case 0x2E: req[0]=0x04;req[1]=0x2E;req[2]=0xF1;req[3]=0x99;req[4]=0x00; break;
                case 0x2F: req[0]=0x04;req[1]=0x2F;req[2]=0x00;req[3]=0x01;req[4]=0x00; break;
                case 0x31: req[0]=0x04;req[1]=0x31;req[2]=0x01;req[3]=0xFF;req[4]=0x00; break;
                case 0x01: req[0]=0x02;req[1]=0x01;req[2]=0x00; break;
                case 0x09: req[0]=0x02;req[1]=0x09;req[2]=0x00; break;
            }
            { uint32_t r; uint8_t d[8]; uint8_t l; int c=30; while(canDriver.readMessage(r,d,l)&&c-->0){} }
            canDriver.sendMessage(txId, req, 8);
            bool positive=false, responded=false; uint8_t nrc=0;
            uint32_t t0=millis();
            while(millis()-t0<350) {
                uint32_t rid; uint8_t rd[8]; uint8_t rl;
                if(canDriver.readMessage(rid,rd,rl)&&rid==rxId&&rl>=2) {
                    if(rd[1]==(probes[p].svc+0x40)){positive=true;responded=true;break;}
                    if(rd[1]==0x7F&&rl>=3){nrc=rd[3];responded=true;break;}
                }
                delay(1);
            }
            bool supported = positive||(responded&&nrc!=0x11&&nrc!=0x12);
            if(supported) {
                if(svcFound>0) svcList+=",";
                svcList+="{\"id\":"+String(probes[p].svc)+",\"n\":\""+String(probes[p].name)+"\"";
                svcList+=",\"ok\":"+String(positive?"true":"false");
                if(!positive&&responded) svcList+=",\"nrc\":"+String(nrc);
                svcList+="}";
                svcFound++;
            }
        }
        svcList+="]";

        // ── Read DIDs via UDSClient ──
        if(extOK){udsClient->diagnosticSessionControl(UDS_SESSION_EXTENDED);delay(30);}
        String didList="["; int didFound=0;
        for(uint8_t di=0;di<numDIDs;di++) {
            if(webBridge.taskShouldAbort()) break;
            uint8_t data[64]; uint8_t dlen=(uint8_t)sizeof(data);
            if(udsClient->readDataByIdentifier(stdDIDs[di].did,data,&dlen)) {
                if(didFound>0) didList+=",";
                didList+="{\"did\":\""+String(stdDIDs[di].did,HEX)+"\",\"n\":\""+String(stdDIDs[di].name)+"\"";
                bool ascii=true;
                for(uint16_t b=0;b<dlen;b++){if(data[b]<0x20||data[b]>0x7E){ascii=false;break;}}
                if(ascii&&dlen>0&&dlen<=48) {
                    String val=""; for(uint16_t b=0;b<dlen;b++) val+=(char)data[b];
                    didList+=",\"v\":\""+val+"\"";
                    if(stdDIDs[di].did==0xF190&&globalVIN.length()==0) globalVIN=val;
                } else {
                    String hex=""; for(uint16_t b=0;b<dlen&&b<32;b++){if(b)hex+=" ";if(data[b]<0x10)hex+="0";hex+=String(data[b],HEX);}
                    didList+=",\"h\":\""+hex+"\"";
                }
                didList+=",\"l\":"+String(dlen)+"}"; didFound++;
            }
        }
        didList+="]";
        webBridge.wsLogf("info","[DEEP]   %d servicios, %d DIDs leidos",svcFound,didFound);

        // ── Security probe ──
        String secJson="\"none\"";
        { uint8_t seed[32]; uint8_t seedLen=0;
          bool sOk=udsClient->requestSeed(0x01,seed,&seedLen);
          if(sOk&&seedLen>0) {
            secJson="{\"lvl\":1,\"sl\":"+String(seedLen)+",\"s\":\"";
            for(uint8_t b=0;b<seedLen&&b<16;b++){if(b)secJson+=" ";if(seed[b]<0x10)secJson+="0";secJson+=String(seed[b],HEX);}
            secJson+="\",\"locked\":true}";
          } else {
            uint8_t n=udsClient->getLastNRC();
            if(n==0x12||n==0x11) secJson="{\"lvl\":0,\"st\":\"no_support\"}";
            else if(n==0x33) secJson="{\"lvl\":1,\"st\":\"denied\"}";
            else if(n==0x36) secJson="{\"lvl\":1,\"st\":\"exceeded\"}";
            else if(n==0x37) secJson="{\"lvl\":1,\"st\":\"time_delay\"}";
            else secJson="{\"lvl\":1,\"st\":\"nrc_"+String(n)+"\"}";
          }
        }

        // ── DTCs from this ECU ──
        String dtcJson="\"none\"";
        { uint8_t dd[256]; uint8_t dl=(uint8_t)sizeof(dd);
          if(udsClient->readDTCByStatusMask(0xFF,dd,&dl)&&dl>=3) {
            int nDTC=(dl-3)/4;
            dtcJson="{\"cnt\":"+String(nDTC)+",\"c\":[";
            for(int d=0;d<nDTC&&d<20;d++){
                int off=3+d*4;
                if(off+3<=(int)dl){
                    if(d)dtcJson+=",";
                    uint32_t dtc=((uint32_t)dd[off]<<16)|((uint32_t)dd[off+1]<<8)|dd[off+2];
                    dtcJson+="{\"r\":\""+String(dtc,HEX)+"\",\"s\":"+String(dd[off+3])+"}";
                }
            }
            dtcJson+="]}";
          }
        }

        udsClient->diagnosticSessionControl(UDS_SESSION_DEFAULT);
        delay(30);

        if(ei>0) ecuJson+=",";
        ecuJson+="{\"tx\":\"0x"+String(txId,HEX)+"\",\"rx\":\"0x"+String(rxId,HEX)+"\"";
        ecuJson+=",\"name\":\""+String(ecu.name)+"\"";
        ecuJson+=",\"ext\":"+String(extOK?"true":"false");
        ecuJson+=",\"svc\":"+svcList+",\"did\":"+didList;
        ecuJson+=",\"sec\":"+secJson+",\"dtc\":"+dtcJson+"}";
        webBridge.wsTaskProgress(22+((ei+1)*50/ecus.size()),(String("ECU ")+String(ei+1)+"/"+String(ecus.size())).c_str());
        webBridge.wsFlush();
    }
    ecuJson+="]";
    if(webBridge.taskShouldAbort()){webBridge.wsTaskComplete(false,"Cancelado");return;}

    // ── Fase 4: Analisis profundo de tráfico (8s) ──
    webBridge.wsLog("info","[DEEP] === FASE 4/5: Analisis profundo de trafico 8s ===");
    webBridge.wsTaskProgress(75,"Analizando trafico...");
    webBridge.wsFlush();

    struct ByteAnalysis { uint8_t bMin; uint8_t bMax; uint16_t bChg; };
    struct IdFreq {
        uint32_t id; uint16_t count; uint8_t sample[8]; uint8_t first[8]; uint8_t dlc;
        ByteAnalysis ba[8]; uint8_t prev[8]; bool hasPrev; uint32_t firstMs; uint32_t lastMs;
    };
    std::vector<IdFreq> idFreqs;
    idFreqs.reserve(128);
    {
        uint32_t captureStart=millis(); const uint32_t CAPTURE_MS=8000; uint32_t frameCnt=0;
        while(millis()-captureStart<CAPTURE_MS) {
            if(webBridge.taskShouldAbort()) break;
            uint32_t fid; uint8_t fd[8]; uint8_t fl;
            // Leer CAN-HS (MCP2515)
            if(canDriver.readMessage(fid,fd,fl)) {
                frameCnt++; uint32_t now=millis();
                bool found=false;
                for(auto&x:idFreqs) {
                    if(x.id==fid){
                        x.count++; x.lastMs=now;
                        for(uint8_t b=0;b<fl&&b<8;b++){
                            if(fd[b]<x.ba[b].bMin)x.ba[b].bMin=fd[b];
                            if(fd[b]>x.ba[b].bMax)x.ba[b].bMax=fd[b];
                            if(x.hasPrev&&fd[b]!=x.prev[b])x.ba[b].bChg++;
                        }
                        memcpy(x.prev,fd,8); memcpy(x.sample,fd,8); x.hasPrev=true;
                        found=true; break;
                    }
                }
                if(!found&&idFreqs.size()<128){
                    IdFreq n={}; n.id=fid; n.count=1; n.dlc=fl; n.hasPrev=false;
                    n.firstMs=now; n.lastMs=now; memcpy(n.sample,fd,8); memcpy(n.first,fd,8);
                    for(uint8_t b=0;b<8;b++){n.ba[b].bMin=(b<fl)?fd[b]:0;n.ba[b].bMax=(b<fl)?fd[b]:0;n.ba[b].bChg=0;}
                    idFreqs.push_back(n);
                }
            }
            // Leer SWCAN (TWAI 33.3k) — capturar también tráfico single-wire
            if(swcanDriver.readMessage(fid,fd,fl)) {
                frameCnt++; uint32_t now=millis();
                bool found=false;
                for(auto&x:idFreqs) {
                    if(x.id==fid){
                        x.count++; x.lastMs=now;
                        for(uint8_t b=0;b<fl&&b<8;b++){
                            if(fd[b]<x.ba[b].bMin)x.ba[b].bMin=fd[b];
                            if(fd[b]>x.ba[b].bMax)x.ba[b].bMax=fd[b];
                            if(x.hasPrev&&fd[b]!=x.prev[b])x.ba[b].bChg++;
                        }
                        memcpy(x.prev,fd,8); memcpy(x.sample,fd,8); x.hasPrev=true;
                        found=true; break;
                    }
                }
                if(!found&&idFreqs.size()<128){
                    IdFreq n={}; n.id=fid; n.count=1; n.dlc=fl; n.hasPrev=false;
                    n.firstMs=now; n.lastMs=now; memcpy(n.sample,fd,8); memcpy(n.first,fd,8);
                    for(uint8_t b=0;b<8;b++){n.ba[b].bMin=(b<fl)?fd[b]:0;n.ba[b].bMax=(b<fl)?fd[b]:0;n.ba[b].bChg=0;}
                    idFreqs.push_back(n);
                }
            }
            delay(1);
        }
        webBridge.wsLogf("info","[DEEP] %d frames analizados, %d IDs unicos",frameCnt,(int)idFreqs.size());
    }
    std::sort(idFreqs.begin(),idFreqs.end(),[](const IdFreq&a,const IdFreq&b){return a.count>b.count;});

    auto classifyByte=[](const ByteAnalysis&ba,uint16_t totalCount)->const char*{
        if(ba.bChg==0) return "const";
        uint8_t range=ba.bMax-ba.bMin; float changeRate=(float)ba.bChg/(float)totalCount;
        if(changeRate>0.85f&&range>200) return "crc";
        if(changeRate>0.80f&&range>240) return "counter";
        if(changeRate>0.15f&&range>5) return "sensor";
        if(changeRate>0.01f&&range<=5) return "flag";
        if(changeRate>0.01f) return "sensor";
        return "rare";
    };
    auto decodeSignal=[](const GMSignalDef&sig,const uint8_t*data)->float{
        uint32_t raw=0;
        if(sig.bigEndian){for(uint8_t i=0;i<sig.len;i++)raw=(raw<<8)|data[sig.startByte+i];}
        else{raw=data[sig.startByte];}
        return(float)raw*sig.factor+sig.offset;
    };
    if(webBridge.taskShouldAbort()){webBridge.wsTaskComplete(false,"Cancelado");return;}

    // ── Fase 5: Build enhanced profile JSON + save ──
    webBridge.wsLog("info","[DEEP] === FASE 5/5: Generando perfil completo ===");
    webBridge.wsTaskProgress(90,"Guardando perfil...");
    webBridge.wsFlush();

    String pMake=String(vFinger->getMake()); String pModel=String(vFinger->getModel());
    if(pMake=="Unknown"&&globalVIN.length()>=3){
        String wmi=globalVIN.substring(0,3);
        if(wmi=="1G1"||wmi=="2G1")pMake="Chevrolet";
        else if(wmi=="1GC"||wmi=="3GC"){pMake="Chevrolet";pModel="Truck";}
        else if(wmi=="1G2")pMake="Pontiac";
        else if(wmi=="1GK"||wmi=="1GT")pMake="GMC";
        else if(wmi=="1G6")pMake="Cadillac";
        else if(wmi=="JS3"||wmi=="2S3")pMake="Suzuki";
        else if(wmi=="1GN"){pMake="Chevrolet";pModel="SUV";}
        else if(wmi=="5GA")pMake="Buick";
        else pMake="VIN:"+wmi;
    }
    uint32_t profileTS=millis()/1000;

    // Build id_freq JSON with analysis
    String freqJson="[";
    int catPwr=0,catBody=0,catChas=0,catComf=0,catNet=0,catDiag=0,catUnk=0;
    int totalSensors=0,totalCounters=0,totalFlags=0;

    for(size_t i=0;i<idFreqs.size();i++){
        auto&fr=idFreqs[i]; if(i>0)freqJson+=",";
        const GMCanSignal*info=gmLookup(fr.id);
        const char*modN=info?info->mod:"UNK";
        const char*funcN=info?info->func:"";
        const char*catN=info?info->cat:"unk";
        if(info){
            if(!strcmp(catN,"pwr"))catPwr++;else if(!strcmp(catN,"body"))catBody++;
            else if(!strcmp(catN,"chas"))catChas++;else if(!strcmp(catN,"comf"))catComf++;
            else if(!strcmp(catN,"net"))catNet++;else if(!strcmp(catN,"diag"))catDiag++;
        } else catUnk++;

        uint16_t periodMs=0; if(fr.count>1)periodMs=(fr.lastMs-fr.firstMs)/(fr.count-1);
        float hz=(fr.count>0&&fr.lastMs>fr.firstMs)?(float)(fr.count*1000)/(float)(fr.lastMs-fr.firstMs):(float)fr.count/8.0f;
        const char*rateType="event";
        if(hz>=40)rateType="fast";else if(hz>=5)rateType="periodic";else if(hz>=0.5f)rateType="slow";

        freqJson+="{\"id\":"+String(fr.id)+",\"hz\":"+String(hz,1)+",\"cnt\":"+String(fr.count);
        freqJson+=",\"dlc\":"+String(fr.dlc)+",\"per\":"+String(periodMs)+",\"rt\":\""+String(rateType)+"\"";
        freqJson+=",\"mod\":\""+String(modN)+"\"";
        if(funcN[0]) freqJson+=",\"fn\":\""+String(funcN)+"\"";
        freqJson+=",\"cat\":\""+String(catN)+"\"";
        freqJson+=",\"s\":\"";
        for(uint8_t b=0;b<fr.dlc;b++){if(b)freqJson+=" ";if(fr.sample[b]<0x10)freqJson+="0";freqJson+=String(fr.sample[b],HEX);}
        freqJson+="\"";

        freqJson+=",\"ba\":["; int dynBytes=0;
        for(uint8_t b=0;b<fr.dlc&&b<8;b++){
            if(b>0)freqJson+=",";
            const char*bType=classifyByte(fr.ba[b],fr.count);
            freqJson+="{\"mn\":"+String(fr.ba[b].bMin)+",\"mx\":"+String(fr.ba[b].bMax);
            freqJson+=",\"ch\":"+String(fr.ba[b].bChg)+",\"t\":\""+String(bType)+"\"}";
            if(!strcmp(bType,"sensor")){totalSensors++;dynBytes++;}
            else if(!strcmp(bType,"counter")){totalCounters++;dynBytes++;}
            else if(!strcmp(bType,"flag")){totalFlags++;dynBytes++;}
            else if(!strcmp(bType,"crc"))dynBytes++;
        }
        freqJson+="],\"dyn\":"+String(dynBytes);

        bool hasSigs=false;
        for(uint16_t si=0;si<GM_SIGNALS_COUNT;si++){
            if(GM_SIGNALS[si].id==fr.id&&(GM_SIGNALS[si].startByte+GM_SIGNALS[si].len)<=fr.dlc){
                if(!hasSigs){freqJson+=",\"sig\":[";hasSigs=true;}else freqJson+=",";
                float val=decodeSignal(GM_SIGNALS[si],fr.sample);
                freqJson+="{\"n\":\""+String(GM_SIGNALS[si].name)+"\",\"v\":"+String(val,2);
                freqJson+=",\"u\":\""+String(GM_SIGNALS[si].unit)+"\",\"b\":"+String(GM_SIGNALS[si].startByte);
                freqJson+=",\"l\":"+String(GM_SIGNALS[si].len)+"}";
            }
        }
        if(hasSigs)freqJson+="]";
        freqJson+="}";
    }
    freqJson+="]";

    webBridge.wsLogf("info","[DEEP] Modulos: %d pwr, %d body, %d chas, %d comf, %d net, %d diag, %d desc",
        catPwr,catBody,catChas,catComf,catNet,catDiag,catUnk);
    webBridge.wsLogf("info","[DEEP] Senales: %d sensores, %d contadores, %d flags",totalSensors,totalCounters,totalFlags);

    String summaryJson="{\"categories\":{\"pwr\":"+String(catPwr)+",\"body\":"+String(catBody);
    summaryJson+=",\"chas\":"+String(catChas)+",\"comf\":"+String(catComf);
    summaryJson+=",\"net\":"+String(catNet)+",\"diag\":"+String(catDiag)+",\"unk\":"+String(catUnk)+"}";
    summaryJson+=",\"signals\":{\"sensors\":"+String(totalSensors)+",\"counters\":"+String(totalCounters);
    summaryJson+=",\"flags\":"+String(totalFlags)+"},\"total_frames\":"+String(idFreqs.empty()?0:idFreqs[0].count);
    summaryJson+=",\"unique_ids\":"+String((int)idFreqs.size())+"}";

    String j="{\"type\":\"result\",\"action\":\"deep_scan\"";
    j+=",\"make\":\""+pMake+"\",\"model\":\""+pModel+"\"";
    j+=",\"vin\":\""+globalVIN+"\"";
    j+=",\"ecu_count\":"+String(ecuCount);
    j+=",\"ids_count\":"+String((int)ids.size());
    j+=",\"summary\":"+summaryJson;
    j+=",\"id_freq\":"+freqJson;
    j+=",\"ecus\":"+ecuJson;

    String profFileSaved="";
    if(hwFsOK){
        if(!LittleFS.exists("/profiles"))LittleFS.mkdir("/profiles");
        String fn="/profiles/"+pMake;
        if(globalVIN.length()>=6)fn+="_"+globalVIN.substring(globalVIN.length()-6);
        fn+=".json";
        File pf=LittleFS.open(fn,"w");
        if(pf){
            pf.print("{\"ts\":");pf.print(profileTS);
            pf.print(",\"make\":\"");pf.print(pMake);
            pf.print("\",\"model\":\"");pf.print(pModel);
            pf.print("\",\"vin\":\"");pf.print(globalVIN);
            pf.print("\",\"ecu_count\":");pf.print(ecuCount);
            pf.print(",\"ids_count\":");pf.print((int)ids.size());
            pf.print(",\"summary\":");pf.print(summaryJson);
            pf.print(",\"id_freq\":");pf.print(freqJson);
            pf.print(",\"ecus\":");pf.print(ecuJson);
            pf.print("}");
            size_t fSize=pf.size(); pf.close();
            profFileSaved=fn.substring(10);
            webBridge.wsLogf("ok","[DEEP] Perfil guardado: %s (%d bytes)",fn.c_str(),(int)fSize);
        } else webBridge.wsLog("warn","[DEEP] No se pudo guardar perfil");
    }
    if(profFileSaved.length()>0) j+=",\"profile_saved\":\""+profFileSaved+"\"";
    j+="}";

    // Save to VehicleDB
    if(vehicleDB.hasActiveVehicle()){
        VehicleProfile*vp=vehicleDB.getActive();
        vehicleDB.updateMeta(pMake.c_str(),pModel.c_str(),globalVIN.c_str(),vFinger->getPlatform(),0);
        vehicleDB.setStageComplete("capture");
        vehicleDB.setStageComplete("fingerprint");
        vehicleDB.setStageComplete("ecu_scan");
        vehicleDB.setStageComplete("deep");
        for(auto&ecu:ecus){
            uint32_t txId2=ecu.diag_id&0x7FF; uint32_t rxId2=ecu.arb_id&0x7FF;
            if(txId2==0x7DF)txId2=rxId2-8;
            vehicleDB.addECU(txId2,rxId2,ecu.name,false);
        }
        vehicleDB.clearTraffic();
        for(auto&fr:idFreqs){
            TrafficID tid; memset(&tid,0,sizeof(tid));
            tid.id=fr.id; tid.count=fr.count; tid.dlc=fr.dlc;
            uint16_t pMs=(fr.count>1)?(fr.lastMs-fr.firstMs)/(fr.count-1):0; tid.periodMs=pMs;
            float hz2=(fr.count>0&&fr.lastMs>fr.firstMs)?(float)(fr.count*1000)/(float)(fr.lastMs-fr.firstMs):(float)fr.count/8.0f;
            tid.hz=hz2;
            if(hz2>=40)strncpy(tid.rateType,"fast",9);else if(hz2>=5)strncpy(tid.rateType,"periodic",9);
            else if(hz2>=0.5f)strncpy(tid.rateType,"slow",9);else strncpy(tid.rateType,"event",9);
            const GMCanSignal*info2=gmLookup(fr.id);
            if(info2){strncpy(tid.module,info2->mod,sizeof(tid.module)-1);strncpy(tid.function,info2->func,sizeof(tid.function)-1);strncpy(tid.category,info2->cat,sizeof(tid.category)-1);}
            else{strncpy(tid.module,"UNK",sizeof(tid.module)-1);strncpy(tid.category,"unk",sizeof(tid.category)-1);}
            memcpy(tid.sample,fr.sample,8);
            for(uint8_t b=0;b<fr.dlc&&b<8;b++){
                tid.bytes[b].bMin=fr.ba[b].bMin;tid.bytes[b].bMax=fr.ba[b].bMax;
                tid.bytes[b].changes=fr.ba[b].bChg;
                const char*bt=classifyByte(fr.ba[b],fr.count);
                strncpy(tid.bytes[b].type,bt,sizeof(tid.bytes[b].type)-1);
            }
            vehicleDB.addTrafficID(tid);
        }
        // Stats guardados implícitamente via VehicleProfile
        vehicleDB.addCapture(profileTS,8,idFreqs.empty()?0:idFreqs[0].count,idFreqs.size(),0);
        vehicleDB.saveVehicle();
        webBridge.wsLog("ok","[VDB] Datos guardados en base de datos vehicular");
    } else {
        webBridge.wsLog("info","[VDB] Sin vehiculo activo — datos no persistidos");
    }

    webBridge.wsResult(j);
    webBridge.wsLogf("ok","[DEEP] COMPLETO: %s %s VIN:%s %d ECUs %d IDs %d sensores %d flags",
        pMake.c_str(),pModel.c_str(),globalVIN.c_str(),ecuCount,(int)ids.size(),totalSensors,totalFlags);
    webBridge.wsTaskComplete(true,"Perfil vehicular completo generado");
}
