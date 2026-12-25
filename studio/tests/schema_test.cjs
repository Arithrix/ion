// Optional independent validator for the machine-readable agent contract.
const Ajv = require("ajv");
const assert = require("node:assert/strict");
const {execFileSync} = require("node:child_process");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");

const root = fs.mkdtempSync(path.join(os.tmpdir(), "ion-contract-"));
function call(args, edit) {
  const input = edit ? JSON.stringify(edit) : undefined;
  return JSON.parse(execFileSync(process.argv[2], ["--compact", ...args], {
    env: {...process.env, ION_STUDIO_HOME: root}, input, encoding: "utf8", timeout: 15000
  }));
}
try {
  const ajv = new Ajv({strict: true, strictRequired: false, allErrors: true});
  const check = Object.fromEntries(["edit", "song", "project"].map(name => [
    name, ajv.compile(call(["schema", name]))
  ]));
  const caps = call(["capabilities"]);
  assert.equal(caps.timeline.max_overview,256);
  assert.deepEqual(caps.print.taps,["post","dry","instrument"]);
  assert.equal(caps.print.project_written,false);
  assert.equal(caps.print.bits,32);
  const probe = call(["new","Resample","-"], {tracks:[{track:1,engine:"chip"}],
    ops:[{op:"notes",pattern:"01",items:[{track:1,row:0,note:60,gate:1}]}]});
  for(const target of caps.print.targets) {
    const result = call(["print","Resample","--source","track1","--target",target,"--end","2",
                        "--revision",probe.revision]);
    assert.equal(result.target,target);
    assert.equal(result.frames,12000);
    if(target==="file") assert(!result.edit);
    else assert(check.edit(result.edit),JSON.stringify(check.edit.errors));
  }
  assert(caps.operations.includes("steps"));
  assert.deepEqual(caps.steps.modes,["empty","overlay","replace","hit"]);
  const line={op:"steps",pattern:"01",track:2,from:4,line:"@0.low:v84 .",repeat:2,stride:2};
  assert(check.edit({ops:[line]}),JSON.stringify(check.edit.errors));
  for(const bad of [{line:""},{mode:"hit"},{track:0},{repeat:0},{stride:0},{from:512},{delay:1},{gate:false},
                    {ratchet:17},{chance:-1},{hit:128},{velocity:0},{extra:1},{mode:"all"}])
    assert(!check.edit({ops:[{...line,...bad}]}),JSON.stringify(bad));
  const rows=call(["steps","Resample","--pattern","01","--track","1","--pitch","60"]);
  assert(check.edit({ops:rows.ops}),JSON.stringify(check.edit.errors));
  assert.equal(caps.groove.max_steps,384);
  assert(caps.operations.includes("groove"));
  const groove = {op:"groove",pattern:"01",track:1,last_track:4,divisions:3,group:12.5,strength:35,
                  swing:15,jitter:5,offset:-2,dynamics:7,seed:41,from:0,end:16,pitches:[60,66]};
  const source = {track:2,pattern:"02",cycle:16};
  const steps = [null,{shift:4.25,gate:.12,velocity:95.5},{}];
  assert(check.edit({ops:[groove,{...groove,source,accent:50},{...groove,steps,length:40}]}),
         JSON.stringify(check.edit.errors));
  for(const bad of [{steps,source},{source:{}},{source:{track:2,cycle:0}},{divisions:25},{strength:true},
                    {steps:[{gate:0}]},{steps:[{velocity:128}]},{steps:[]},{steps:[{shift:-51}]},{jitter:51},
                    {pitches:[64,64]},{dynamics:65},{seed:65536},{group:-1}])
    assert(!check.edit({ops:[{...groove,...bad}]}),JSON.stringify(bad));
  assert(caps.brief.pass_isolation && caps.brief.max_rows === 64);
  assert(caps.operations.includes("scenes") && caps.scenes.max_items === 32);
  const run={op:"scenes",order:0,occurrence:1,link:true,ripple:true,items:[
    {label:"Sparse",tracks:[1,3],repeat:2},{},{tracks:[],as:"gap"}]};
  assert(check.edit({ops:[run]}),JSON.stringify(check.edit.errors));
  for(const invalid of [{order:-1},{occurrence:64},{after:true},{link:1},{items:[]},{items:[{tracks:[1,1]}]},
                        {items:[{repeat:0}]},{items:[{tracks:[0]}]},{items:[{as:""}]},{items:[{typo:1}]}])
    assert(!check.edit({ops:[{...run,...invalid}]}),JSON.stringify(invalid));
  assert(caps.operations.includes("chart"));
  const lineOp = {op:"chart",line:"| Dbmaj9(#11)/Ab |"};
  for(const mode of caps.chart.modes){
    const withAt = ["slot","insert"].includes(mode);
    const op = {...lineOp,mode,rows:2,color:9,...(withAt?{at:0}:{})};
    assert(check.edit({ops:[op]}),JSON.stringify(check.edit.errors));
    if(withAt) delete op.at; else op.at=0;
    assert(!check.edit({ops:[op]}),JSON.stringify(op));
  }
  for(const invalid of [{mode:"bad"},{line:""},{line:true},{color:6},{rows:0},{rows:513},{at:0},{repeat:4}])
    assert(!check.edit({ops:[{...lineOp,...invalid}]}),JSON.stringify(invalid));
  const partsRoute = {op:"parts",after_order:0,parts:[{track:1,pick:"upper"},{track:2,pick:"bass",play:"stack"}]};
  const partsStart = {op:"parts",start:true,parts:partsRoute.parts};
  assert(caps.chord_parts.start);
  assert(check.edit({ops:[partsStart]}),JSON.stringify(check.edit.errors));
  for(const invalid of [{start:false},{after_order:0},{row:0},{order:0},{replace:true}])
    assert(!check.edit({ops:[{...partsStart,...invalid}]}),JSON.stringify(invalid));
  const partsAt = {op:"parts",order:0,row:1,replace:true,first:0,end:3,ripple:true,
              parts:[{track:3,pick:"voices",voices:[1,4,13],play:"pulse",step:3,octave:1,accent:-12}]};
  for(const partsOp of [partsRoute,partsAt]) assert(check.edit({ops:[partsOp]}),JSON.stringify(check.edit.errors));
  for(const invalid of [{...partsRoute,order:0},{...partsRoute,replace:true},{...partsRoute,row:0},{...partsAt,row:512},
                        {...partsAt,after_order:1},{...partsRoute,parts:[]},{op:"parts",parts:partsRoute.parts}])
    assert(!check.edit({ops:[invalid]}),JSON.stringify(invalid));
  for(const invalid of [{pick:"off"},{pick:"voices"},{pick:"upper",voices:[1]},{pick:"voices",voices:[1,1]},
                        {step:2},{play:"draft",step:1},{play:"stack",step:1},{accent:-127},{octave:4},{track:9}])
    assert(!check.edit({ops:[{...partsRoute,parts:[{...partsRoute.parts[0],...invalid}]}]}),JSON.stringify(invalid));
  const trialParts = {setup:"loft",song:{harmony:{draft:[{symbol:"Dbmaj9(#11)/Ab"}]}}};
  call(["new","Parts","-"],trialParts);
  const brief = call(["brief","Parts","--at","70","--edit","-"],{song:{order:[{pattern:"01",repeat:2}]}});
  assert(brief.target.strategy === "isolate");
  assert(check.edit({ops:[...brief.target.prepare,...brief.target.lines]}),JSON.stringify(check.edit.errors));
  for(const layout of caps.chord_parts.layouts) {
    const plan = call(["parts","Parts","--layout",layout]);
    assert(check.edit({ops:[plan.op]}),JSON.stringify(check.edit.errors));
  }
  const setups = call(["setups"]);
  assert.equal(setups.setups.length, caps.setups.factory);
  for(const {id,edit} of setups.setups) {
    assert(check.edit(edit), JSON.stringify(check.edit.errors));
    assert(check.edit({setup:{id,tracks:[1,2],balance:false,variants:{"2":"tape"}}}), JSON.stringify(check.edit.errors));
  }
  for (const setup of ["wrong",null,[],false,{id:"loft",tracks:[]},{id:"pulse",tracks:[9]},
                       {id:"tape",tracks:[1,1]},{id:"pixel",balance:1},{id:"organ",variants:{"x":"prism"}}])
    assert(!check.edit({setup}),JSON.stringify(setup));
  const kits = call(["kits"]);
  assert.equal(kits.kits.length, caps.kits.factory);
  for(const {id:kit} of kits.kits){
    const samples = call(["kits","--id",kit]).kits[0].pads.map(({pad,drum})=>({pad,drum}));
    assert.equal(samples.length, caps.kits.pads);
    for(const kit_mode of kits.modes)
      assert(check.edit({tracks:[{track:1,kit,kit_mode,samples}]}), JSON.stringify(check.edit.errors));
    assert(check.edit({tracks:[{track:1,kit,reset_keys:true,engine:"drum"}]}),JSON.stringify(check.edit.errors));
  }
  for(const bad of [{kit:"unknown"},{kit_mode:"fill"},{reset_keys:true},{kit:"arc",engine:"fm"},
                    {kit:"arc",sound:"rubber"},{kit:"sub",kit_mode:"fill",reset_keys:true},
                    {kit:"arc",kit_mode:"one"},{samples:[{pad:1,drum:"sub.kick",file:"x.wav"}]},
                    {samples:[{pad:1,drum:"arc.unknown"}]}])
    assert(!check.edit({tracks:[{track:1,...bad}]}),JSON.stringify(bad));
  const sounds = call(["sounds","--factory"]);
  assert.equal(sounds.total, caps.sounds.factory);
  for (const {engine,id:sound} of sounds.items) {
    for(const changes of [{engine,sound},{sound}])
      assert(check.edit({tracks:[{track:1,...changes}]}),sound);
  }
  assert(check.edit({tracks:[{track:1,sound:"user:My FM"}]}));
  for(const attrs of [{sound:"user:../name"},{sound:"unknown"},{sound:"rubber",engine:"fm"},
                      {sound:"felt_tines",samples:[]},{sound:"felt_tines",fm_patch:{file:"x.syx"}}])
    assert(!check.edit({tracks:[{track:1,...attrs}]}),JSON.stringify(attrs));
  const draw={op:"curve",action:"draw",target:"track1.pan",from:0,through:32,a:-1,b:1};
  for(const wave of caps.automation_shapes.waves)
    assert(check.edit({ops:[{...draw,wave}]}), JSON.stringify(check.edit.errors));
  for(const spec of [{wave:"swell",cycles:129},{wave:"ease",cycles:2},{wave:"ramp",split:.5},
                     {wave:"pulse",split:1},{wave:"pump",seed:0},{wave:"random",seed:-1},
                     {wave:"drift",seed:65536},{wave:"triangle",a:true},{wave:"other"}])
    assert(!check.edit({ops:[{...draw,...spec}]}), JSON.stringify(spec));
  const lead={op:"lead",action:"fit",pins:[0],profile:"open",low:30,high:99,keep_top:true,loop:true};
  const move={op:"lead",action:"move",index:1,voice:7,steps:-1};
  const set={op:"lead",action:"set",index:0,pitches:[56,61,65,68,72,75,79]};
  assert(check.edit({song:{harmony:{draft:[{symbol:"Dbmaj9(#11)/Ab",octaves:[0,0,0,0,0,0,1]}]}},
            ops:[lead,move,set,{op:"lead",action:"freeze"},{op:"lead",action:"release",index:0}]}),
         JSON.stringify(check.edit.errors));
  for(const op of [{...lead,pins:[0,0]},{...lead,profile:"wrong"},{...lead,low:-1},
                   {...move,steps:0},{...move,voice:0},{...set,pitches:[56,56]},{...set,pitches:[128]}])
    assert(!check.edit({ops:[op]}),JSON.stringify(op));
  for(const octaves of [[1.1],[11],Array(14).fill(0)])
    assert(!check.edit({song:{harmony:{draft:[{degree:1,octaves}]}}}));
  const pad={op:"chord_pad",pad:16,action:"set"};
  const triggers=Array.from({length:16},(_,i)=>51-i);
  assert.equal(caps.chord_pads.count,16);
  assert(check.edit({song:{harmony:{pad_thru:true, pads:[{pad:1,chord:{degree:1}}]}},ops:[
    {...pad,chord:{symbol:"Dbmaj9(#11)/Ab"},label:"check",trigger:0},
    {...pad,action:"assign",from:"draft",index:0},
    {...pad,action:"assign",from:"favorites",index:31},
    {...pad,action:"swap",with:1},
    {...pad,action:"append"},
    {...pad,action:"clear"},
    {op:pad.op,action:"map",triggers}
  ]}),JSON.stringify(check.edit.errors));
  for(const op of [pad,{...pad,trigger:128},{...pad,pad:0,label:"a"},
                   {...pad,action:"assign",from:"favorites",index:32},
                   {op:pad.op,action:"map",triggers:[1,2]},
                   {op:pad.op,action:"map",triggers:Array(16).fill(36)}])
    assert(!check.edit({ops:[op]}),JSON.stringify(op));
  const cross={op:"clip",scope:"song",action:"crossfade",index:1,with:0};
  for (const curve of ["linear","power","smooth"])
    assert(check.edit({ops:[{...cross,curve},
            {op:"clip",action:"update",pattern:"01",index:0,changes:{fade_in_curve:curve,fade_out_curve:curve}}]}),
            JSON.stringify(check.edit.errors));
  for (const attrs of [{curve:"cubic"}, {with:1024}, {scope:"pattern",pattern:"01"},{with:undefined}])
    assert(!check.edit({ops:[{...cross,...attrs}]}));
  for (const [type, ids] of Object.entries(caps.effect_presets)) {
    const presets = call(["effect-presets",type]);
    const controls = call(["catalog",type]);
    assert(ids.includes("default") && ids.length >= 4);
    assert.deepEqual(Object.keys(presets).sort(),[...ids].sort());
    for (const preset of ids) {
      const {params, name, description} = presets[preset];
      assert(name && description);
      assert.deepEqual(Object.keys(params).sort(),Object.keys(controls).filter(k => k !== "key").sort());
      for (const [k,v] of Object.entries(params))
        assert(v >= controls[k].min && v <= controls[k].max, type+" "+preset+" "+k);
      assert(check.edit({inserts:[{type, scope:"master",slot:2,preset,amount:.5}]}));
    }
  }
  for (const attrs of [{preset:"de_ess"},{amount:.5},{preset:"default",amount:1.1}])
    assert(!check.edit({inserts:[{type:"transient",scope:"master",slot:2,...attrs}]}));
  for (const table of [...caps.engines, ...caps.effects, "mixer", "mod"]) {
    if (table === "none") continue;
    const result = call(["catalog", table]);
    assert(Object.keys(result).length, table);
    for (const [key, p] of Object.entries(result)) {
      assert(p.max >= p.default && p.min <= p.default, table + "." + key);
      if (p.choices) assert(p.choices.length === p.max + 1);
    }
  }
  const change = {
    tracks: caps.engines.map((engine, i) => ({track: i+1, engine, output: i%2 ? "master" : "group3"})),
    inserts: caps.effects.slice(1).map((type,i) => ({scope: "track"+(i+1), slot: 1, type,
                                                     preset:caps.effect_presets[type][1], amount:.75})),
    swap_inserts: [{scope:"track1",a:1,b:3}],
    mixes: [{action:"store",name:"Current"},{action:"store",name:"Quiet",from:"Current",params:{"master.fader":-6}},
            {action:"rename",name:"Quiet",to:"Trim"},{action:"recall",name:"Current",part:"eq",scope:"track1",amount:.4}],
    cc: [{cc: 22, channel: "any", target: "track1.pan", lo: 0.25, hi: 0.75}],
    song: {bpm: 143, rows_per_beat: 6, beats_per_bar: 3, swing: 0.1, note_chase:"all", group_names:["A","B","C","D"]},
    ops: [
      {op:"pattern", pattern:"01", rows:18},
      {op:"pattern", pattern:"02", copy:"01", name:"Copy"},
      {op:"point", pattern:"02", target:"track2.midi.pressure", row:0, value:0},
      {op:"point", pattern:"02", target:"track2.midi.bend", row:1, value:-8192},
      {op:"point", pattern:"02", target:"track2.midi.wheel", row:1, value:127},
      {op:"order", action:"insert", entry:{pattern:"02", repeat:2}},
      {op:"order", action:"update", index:1, entry:{label:"Linked"}},
      {op:"point", target:"master.fader", row:22.25, value:-10, curve:"smooth"},
      {op:"order",action:"move",index:1,to:0,ripple:true},
      {op:"order",action:"move",index:0,to:1,ripple:true},
      {op:"sections",action:"copy",index:0,count:2,ripple:true},
      {op:"sections",action:"remove",index:2,count:2,ripple:true},
      {op:"point", pattern:"01", target:"master.fader", row:0, value:-10, curve:"smooth"},
      {op:"point", pattern:"01", target:"master.fader", row:0, value:-9},
      {op:"point", pattern:"01", target:"master.fader", row:12.5, value:-4},
      {op:"curve", action:"copy", pattern:"01", target:"master.fader", from:0, through:12.5,
        row:0, to_pattern:null, to_target:"track5.fader", length:24},
      {op:"curve", action:"scale", target:"track5.fader", from:0, through:24, offset:-2},
      {op:"curve", action:"shape", target:"track5.fader", from:0, through:24, curve:"linear"},
      {op:"curve", action:"thin", target:"track5.fader", from:0, through:24, tolerance:0.1},
      {op:"curve", action:"reverse", target:"track5.fader", from:0, through:24},
      {op:"curve", action:"move", target:"track5.fader", from:0, through:24, row:4},
      {op:"curve", action:"remove", target:"track5.fader", from:4, through:28},
      {op:"slot", action:"insert", chord:{symbol:"Cmaj13(#11)"}},
      {op:"tone", action:"add", index:0, offset:24},
      {op:"tone", action:"move", index:0, offset:24, to:36},
      {op:"tone", action:"remove", index:0, offset:36},
      {op:"idea", action:"store", name:"Study"},
      {op:"slot", action:"update", index:0, chord:{rows:6, voicing:"drop24"}},
      {op:"favorite", action:"insert", chord:{degree:1, quality:"custom", custom:[0,7,12]}}
    ]
  };
  assert(check.edit(change), JSON.stringify(check.edit.errors));
  assert(caps.operations.includes("clip") && caps.clip_modes.includes("fit"));
  assert(caps.operations.includes("comp") && caps.takes.max_passes === 16);
  const takeEdit = {op:"comp",file:"recordings/fixture.wav",pattern:"01",track:1,row:0,take:1};
  assert(check.edit({ops:[takeEdit]}),JSON.stringify(check.edit.errors));
  assert(!check.edit({ops:[{...takeEdit,picks:[0,1,2]}]}));
  assert(!check.edit({ops:[{...takeEdit,take:0}]}));
  assert(check.edit({ops:[{op:"comp",file:takeEdit.file,mode:"update",picks:[0,1,2],fade_ms:10}]}));
  assert(caps.operations.includes("cell") && caps.operations.includes("note"));
  const region = {pattern:"01",track:1,from:0,end:4,pitches:[60,64]};
  assert(check.edit({ops:[
    {op:"transform",...region,velocity:70},
    {op:"copy",...region,row:4,to_track:2,move:true,overlay:true},
    {op:"erase",...region}
  ]}),JSON.stringify(check.edit.errors));
  for (const pitches of [[],[0,0],[1.1],[-1],[128],"60"])
    assert(!check.edit({ops:[{op:"erase",...region,pitches}]}));
  assert(!check.edit({ops:[{op:"transform",...region}]}));
  assert(!check.edit({ops:[{op:"copy",...region,row:4,replace:true,overlay:true}]}));
  assert(caps.operations.includes("read_chords"));
  assert(caps.operations.includes("play_chords"));
  assert(caps.operations.includes("cue"));
  const addCue={op:"cue",action:"add",id:"ask-2",row:4,end:12,status:"open",title:"Check",owner:"Agent"};
  assert(check.edit({ops:[addCue,
    {op:"cue",action:"reply",id:"ask-2",by:"Agent",text:"Reviewed",status:"done"},
    {op:"cue",action:"update",id:"ask-2",row:-1,end:0,track:0},
    {op:"cue",action:"remove",id:"ask-2"}]}),JSON.stringify(check.edit.errors));
  for(const bad of [{id:"with spaces"},{status:"bad"},{title:""},{row:-2},{end:131073},{track:9},{action:"remove"}])
    assert(!check.edit({ops:[{...addCue,...bad}]}));
  assert(!check.edit({ops:[{op:"cue",action:"update",id:"a"}]}));
  const theory=call(["harmony"]);
  assert(theory.play_modes.length===9 && theory.step_picks.includes("tie"));
  const play={mode:"custom",step_rows:2,steps:[{pick:"voices",voices:[1,3],accent:3},{pick:"tie"},{pick:"rest"}]};
  assert(check.edit({ops:[{op:"play_chords",play},{op:"play_chords",source:0,start_slot:1,count:2},
    {op:"slot",action:"update",index:0,chord:{play}}]}),JSON.stringify(check.edit.errors));
  for (const wrong of [{mode:"custom"},{mode:"stack",steps:play.steps},{mode:"custom",steps:[{pick:"voices"}]},
                      {mode:"custom",steps:[{pick:"high",voices:[1]}]},{mode:"bounce",step_rows:33}])
    assert(!check.edit({ops:[{op:"play_chords",play:wrong}]}));
  assert(!check.edit({ops:[{op:"play_chords",play,source:1}]}));
  assert(!check.edit({ops:[{op:"cell",pattern:"01",track:1,row:0,chord:{degree:1,play}}]}));
  assert(check.edit({ops:[
    {op:"read_chords",order:0,track:1,window:3,minimum:2,action:"append",fold:true,allow_changes:true},
    {op:"read_chords",pattern:"01",track:1,action:"store",name:"Saved",start_slot:0,count:1}
  ],write_draft:{order:0,track:1,row:0}}),JSON.stringify(check.edit.errors));
  assert(!check.edit({ops:[{op:"read_chords",order:0,pattern:"01",track:1,action:"replace"}]}));
  assert(!check.edit({write_draft:{order:0,pattern:"01",track:1,row:0}}));
  assert(caps.timeline.at && caps.timeline.preview_edit);
  assert(caps.mixes.maximum === 16 && caps.mixes.parts.includes("eq") && caps.swap_inserts);
  assert.equal(caps.media.relink_limit,4096);
  assert.equal(caps.midi_out.slots_per_track,8);
  const route = {channel:16,program:128,thru:true,transpose:-12,cc:[74,0,71]};
  assert(check.edit({song:{midi_out:{track1:route,clock:"transport",delay_ms:15}}}));
  for(const cc of [[1],[64],[-1],[120], [2,3,4,5,6,7,8,9,10]])
    assert(!check.edit({song:{midi_out:{track1:{...route,cc}}}}));
  const replacement = {from:"old.wav",file:"new.wav",uses:3};
  assert(check.edit({relink:[replacement]}));
  for(const links of [[],[{}],[{...replacement,uses:0}],[{...replacement,force:true}]])
    assert(!check.edit({relink:links}));
  assert(caps.export.mix && caps.export.preview_edit);
  assert(caps.export.sources && caps.export.stems && caps.export.spectrum.includes("group4"));
  assert(caps.groups.count === 4 && caps.groups.track_control === "output");
  assert(check.edit({inserts:[{scope:"group4",slot:1,type:"compressor"}]}));
  assert(!check.edit({tracks:[{track:8,output:"delay"}]}));
  assert(!check.edit({song:{group_names:["A"]}}));
  assert(!check.edit({inserts:[{scope:"group5",slot:1,type:"compressor"}]}));
  assert(caps.find_chords.colors.includes("rich") && caps.find_chords.tracker_keys);
  const hit = call(["find-chords","--color","rich","--limit","1"]).matches[0];
  assert(check.edit({ops:[{op:"slot",action:"insert",chord:hit.chord}]}), JSON.stringify(check.edit.errors));
  const match = {row: 2, track: 4, note: 60, delay: 0};
  assert(check.edit({ops:[
    {op:"cell", pattern:"01", track:4, row:2, items:[{note:60, velocity:99}]},
    {op:"note", pattern:"01", match, action:"update", changes:{gate:2}},
    {op:"note", pattern:"01", match, index:0, action:"copy", changes:{track:8}},
    {op:"note", pattern:"01", match, action:"copy", to_pattern:"02"},
    {op:"note", pattern:"01", index:0, action:"remove"},
    {op:"cell", pattern:"01", track:4, row:2, replace:true, chord:{symbol:"Dbmaj9(#11)/Ab"}}
  ]}),JSON.stringify(check.edit.errors));
  const clip = {file:"fixture.wav",row:1,length:3,track:1,mode:"loop",span:0.032,trim_in:1.5,carry_in:.4};
  assert(check.edit({ops:[
    {op:"clips",pattern:"01",items:[clip]},
    {op:"clip",action:"split",pattern:"01",index:0,row:2.125},
    {op:"clip",action:"trim",pattern:"01",index:0,from:1.25,end:2},
    {op:"clip",action:"erase",pattern:"01",index:0,from:1.25,end:1.5},
    {op:"clip",action:"copy",pattern:"01",index:1,to_pattern:"02",row:0,track:8},
    {op:"clip",action:"update",pattern:"01",index:0,changes:{mode:"fit",fade_in:3}},
    {op:"clip",action:"reveal",pattern:"01",index:0},
    {op:"clip",action:"remove",pattern:"01",index:1}
  ]}),JSON.stringify(check.edit.errors));
  assert.equal(caps.clips_per_song,1024);
  const wide = {...clip,row:700,length:5000};
  const audio = {op:"clip",index:0,scope:"song"};
  assert(check.edit({song:{clips:[wide]},ops:[
    {op:"clips",scope:"song",items:[wide]},
    {...audio,action:"split",row:1234.75},
    {...audio,action:"copy",row:11786.5,track:2},
    {...audio,action:"trim",from:713,end:1000},
    {...audio,action:"update",changes:{trim_in:2000}},
    {...audio,action:"erase",from:777,end:888},
    {...audio,action:"remove",index:1000},
    {op:"clip",pattern:"01",index:0,action:"copy",row:13000,to_scope:"song"}
  ]}),JSON.stringify(check.edit.errors));
  for(const bad of [
    {op:"clips",items:[clip]}, {op:"clips",scope:"all",items:[clip]},
    {op:"clips",pattern:"01",items:[wide]}, {...audio,action:"remove",index:1024},
    {...audio,action:"copy",row:0,to_scope:"song"}, {...audio,action:"split",row:1,pattern:"01"}
  ]) assert(!check.edit({ops:[bad]}));
  const info = call(["new","Contract","-"],change);
  assert.equal(info.rows,54);
  const project = call(["show","Contract"]);
  for(const direction of caps.next_chords.directions) {
    const options = call(["next-chords","Contract","--direction",direction,"--chromatic","--limit","7"]);
    assert.equal(options.choices.length,7);
    for(const {operation} of options.choices)
      assert(check.edit({ops:[operation]}),JSON.stringify(check.edit.errors));
  }
  assert(check.project(project), JSON.stringify(check.project.errors));
  assert.equal(project.mixes.length,2);
  const preview = call(["mixes","Contract","Trim"]);
  assert.equal(preview.mixes[0].diff[0].param,"master.fader");
  assert.equal(preview.mixes[0].diff[0].automated,true);
  assert.equal(preview.mixes[0].diff[0].saved,-6);
  assert(check.song(project.song), JSON.stringify(check.song.errors));
  assert.equal(project.cc[0].lo,0.25);
  assert.equal(project.song.harmony.draft[0].rows,6);
  assert.equal(project.song.harmony.ideas[0].name,"Study");
  assert.equal(project.song.harmony.ideas[0].draft[0].quality,"maj13#11");
  assert.equal(project.song.harmony.ideas[0].draft[0].rows,4);
  assert.equal(call(["chord","Db6/9/Ab"]).chord.bass,8);
  assert.equal(project.song.order[1].repeat,2);
  assert.equal(project.song.automation[0].points[0].row,22.25);
  assert.equal(project.song.patterns[0].automation[0].points[0].curve,"smooth");
  assert.equal(project.song.patterns[0].automation[0].points[0].value,-9);
  assert(check.edit({ops:[{op:"order",action:"isolate",index:1,occurrence:1}]}), JSON.stringify(check.edit.errors));
  const revert = {revision:info.revision, cc:[{cc:22,target:null}], ops:[
    {op:"idea",action:"recall",name:"Study"}, {op:"idea",action:"remove",name:"Study"},
    {op:"slot",action:"remove",index:0}, {op:"order",action:"remove",index:1,ripple:true},
    {op:"point",target:"master.fader",row:12.5,pattern:"01",remove:true}
  ]};
  assert(check.edit(revert), JSON.stringify(check.edit.errors));
  call(["apply","Contract","-"],revert);
  const after = call(["show","Contract"]);
  assert(check.project(after), JSON.stringify(check.project.errors));
  assert.equal(after.song.order.length,1);
  assert.equal(after.song.automation[0].points.length,0);
  assert.equal(after.song.harmony.draft.length,0);
  assert.equal(after.cc.length,0);
  assert.equal(after.song.patterns[0].automation[0].points.length,1);
  assert(caps.operations.includes("place_pattern") && caps.pattern_pool.review === "F2");
  assert(caps.doctor.levels.includes("warning"));
  const pool = {ops:[
    {op:"pattern",pattern:"alternative",copy:"01"},
    {op:"place_pattern",action:"insert",pattern:"alternative",index:1,ripple:true},
    {op:"place_pattern",action:"replace",pattern:"01",as:"fork",index:1,occurrence:0,ripple:true},
    {op:"place_pattern",action:"layers",pattern:"alternative",as:"blend",index:1,tracks:[1,3],fit:true},
    {op:"place_pattern",action:"remove_unused",pattern:"alternative"}
  ]};
  assert(check.edit(pool), JSON.stringify(check.edit.errors));
  const poolPreview = call(["apply","Contract","-","--dry-run"],pool);
  assert.equal(poolPreview.patterns.find(p=>p.id==="blend").uses,1);
  for (const invalid of [
    {ops:[{op:"place_pattern",action:"remove_unused",pattern:"01",index:1}]},
    {ops:[{op:"place_pattern",action:"layers",pattern:"01",index:1,tracks:[1]}]},
    {ops:[{op:"place_pattern",action:"layers",pattern:"01",index:1,tracks:[1,1],as:"X"}]},
    {ops:[{op:"place_pattern",action:"replace",pattern:"01",index:1,occurrence:64}]},
    {ops:[{op:"place_pattern",action:"insert",pattern:"01",index:1,fit:true}]},
    {song:{rows_per_beat:0}}, {song:{bpm:900}}, {tracks:[{track:9}]},
    {song:{harmony:{draft:[{symbol:"C",degree:1}]}}}, {song:{harmony:{draft:[{degree:8}]}}}, {oops:1}, {ops:[{op:"missing"}]},
    {ops:[{op:"cell", pattern:"01", track:4, row:2, items:[]}]},
    {ops:[{op:"cell", pattern:"01", track:4, row:2, items:[{note:60,track:3}]}]},
    {ops:[{op:"cell", pattern:"01", track:4, row:2, items:[{note:60}], chord:{symbol:"C"}}]},
    {ops:[{op:"note", pattern:"01", action:"remove"}]},
    {ops:[{op:"note", pattern:"01", index:1, action:"copy"}]},
    {ops:[{op:"note", pattern:"01", index:0, action:"update", changes:{}}]},
    {ops:[{op:"note", pattern:"01", action:"remove", match:{track:1, row:2}}]},
    {ops:[{op:"notes",pattern:"01",items:[{row:1,note:0}]}]},
    {ops:[{op:"clip",action:"split",pattern:"01",index:1}]},
    {ops:[{op:"clip",action:"update",pattern:"01",index:0,changes:{}}]},
    {ops:[{op:"clip",action:"update",pattern:"01",index:0,changes:{mode:"wrong"}}]},
    {ops:[{op:"clip",action:"copy",pattern:"01",index:0,row:2,track:9}]},
    {ops:[{op:"clip",action:"remove",pattern:"01",index:128}]},
    {ops:[{op:"lane",target:"master.fader"}]},
    {ops:[{op:"curve",action:"thin",target:"master.fader",from:0,through:4,tolerance:-1}]},
    {ops:[{op:"curve",action:"copy",target:"master.fader",from:0,through:4}]},
    {ops:[{op:"curve",action:"scale",target:"master.fader",from:0,through:4}]},
    {ops:[{op:"curve",action:"remove",target:"master.fader",from:0,through:4,row:1}]},
    {ops:[{op:"slot",action:"move",index:1,to:0,ripple:true}]},
    {ops:[{op:"tone",action:"move",index:1,offset:10}]},
    {ops:[{op:"tone",action:"add",index:32,offset:1,list:"favorites"}]},
    {ops:[{op:"tone",action:"remove",index:1,offset:37}]},
    {ops:[{op:"order",action:"move",index:0}]},
    {ops:[{op:"order",action:"isolate",index:0,occurrence:64}]},
    {ops:[{op:"order",action:"isolate",index:0}]},
    {ops:[{op:"sections",action:"move",index:0,count:2}]},
    {ops:[{op:"sections",action:"unlink",index:0,to:1,count:2}]},
    {ops:[{op:"order",action:"move",index:1,to:0,ripple:"yes"}]},
    {song:{harmony:{draft:[{degree:1,quality:"custom"}]}}}
  ]) assert(!check.edit(invalid), JSON.stringify(invalid));
  console.log("Ajv validated Studio schemas, catalogs, a multi-engine project and targeted edits");
} finally {
  fs.rmSync(root, {recursive:true, force:true});
}
