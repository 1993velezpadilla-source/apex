local R=reaper
local _,script=R.get_action_context()
local dir=script:match("^(.*[\\/])")
local function write(name,s)
  local f=assert(io.open(dir..name..".tmp","w"))
  f:write(s); f:close(); os.remove(dir..name); assert(os.rename(dir..name..".tmp",dir..name))
end
local function info(key) local ok,v=R.GetAudioDeviceInfo(key); if ok then return v end return "" end
local cases={}
local fxCounts=os.getenv('APEX_MATCHED_DRY')=='1' and {0} or {0,2}
for _,n in ipairs({1,8,16,32,64,128}) do for _,fx in ipairs(fxCounts) do cases[#cases+1]={n,fx} end end
local i=0
local function fail(msg) write("failure.txt",tostring(msg)); R.OnStopButton() end
local function start()
  if info("MODE")=="" then R.Audio_Init() end
  local mode,sr,bs=info("MODE"),info("SRATE"),info("BSIZE")
  write("device.tsv",mode.."\t"..sr.."\t"..bs)
  assert(mode:lower():find("dummy",1,true) and tonumber(sr)==44100 and tonumber(bs)==512,"Dummy Audio configuration not verified")
  i=i+1
  if not cases[i] then write("done.txt","PASS"); return end
  local n,fx=table.unpack(cases[i])
  R.OnStopButton()
  for t=R.CountTracks(0)-1,0,-1 do R.DeleteTrack(R.GetTrack(0,t)) end
  R.SetEditCurPos(0,false,false)
  for t=0,n-1 do
    R.InsertTrackAtIndex(t,false)
    local tr=R.GetTrack(0,t)
    R.SetOnlyTrackSelected(tr)
    local item=R.AddMediaItemToTrack(tr)
    local take=R.AddTakeToMediaItem(item)
    local src=assert(R.PCM_Source_CreateFromFile(dir.."input.wav"))
    R.SetMediaItemTake_Source(take,src)
    R.SetMediaItemInfo_Value(item,"D_POSITION",0)
    R.SetMediaItemInfo_Value(item,"D_LENGTH",12)
    R.SetMediaItemInfo_Value(item,"D_FADEINLEN",0)
    R.SetMediaItemInfo_Value(item,"D_FADEOUTLEN",0)
    if fx==2 then
      assert(R.TrackFX_AddByName(tr,"ReaEQ (Cockos)",false,1)>=0,"missing ReaEQ")
      assert(R.TrackFX_AddByName(tr,"ReaComp (Cockos)",false,1)>=0,"missing ReaComp")
      assert(R.TrackFX_GetCount(tr)==2,"wrong FX count")
    end
  end
  assert(R.CountTracks(0)==n)
  R.UpdateArrange()
  R.SetEditCurPos(0,false,false)
  R.OnPlayButton()
  local begin=R.time_precise()
  local pos=R.GetPlayPosition()
  local peak=0
  write("active.tsv",table.concat({i,n,fx*n,begin},"\t"))
  local function tick()
    local ok,err=pcall(function()
      peak=math.max(peak,R.Track_GetPeakInfo(R.GetMasterTrack(0),0),R.Track_GetPeakInfo(R.GetMasterTrack(0),1))
      local dt=R.time_precise()-begin
      if dt<6 then R.defer(tick); return end
      local advanced=R.GetPlayPosition()-pos
      assert(R.GetPlayState()&1==1 and advanced>0 and peak>0,"transport or audio meter did not advance")
      R.OnStopButton()
      write("case-"..i..".tsv",table.concat({i,n,fx*n,dt,advanced,peak},"\t"))
      local waitStart=R.time_precise()
      local function awaitAck()
        local f=io.open(dir.."ack-"..i..".txt","r")
        if f then f:close(); local ok2,e=pcall(start); if not ok2 then fail(e) end
        elseif R.time_precise()-waitStart>10 then fail("Measurement acknowledgement timeout")
        else R.defer(awaitAck) end
      end
      R.defer(awaitAck)
    end)
    if not ok then fail(err) end
  end
  R.defer(tick)
end
local deadline=R.time_precise()+15
R.Audio_Init()
local function ready()
  local mode,sr,bs=info("MODE"),info("SRATE"),info("BSIZE")
  write("device.tsv",mode.."\t"..sr.."\t"..bs)
  if mode:lower():find("dummy",1,true) and tonumber(sr)==44100 and tonumber(bs)==512 then
    local ok,err=pcall(start); if not ok then fail(err) end
  elseif R.time_precise()>deadline then fail("Dummy Audio configuration not verified after Audio_Init: "..mode.." / "..sr.." / "..bs)
  else R.defer(ready) end
end
R.defer(ready)
