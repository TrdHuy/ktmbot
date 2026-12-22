"""Isolated QA TCP relay: forward unchanged by default; retain only action headers,
movement/cast/item-use/recovery payloads, and selected server gameplay packets, never login payloads.
No dependency on GameDB and no changes to the GameServer or bot binary.
An explicit QA fault may suppress forwarding of the first complete client C107.
Its client-to-relay capture remains truthful; a separate artifact records the drop.
Framing is independently checked against ktmcore serialization/framing.cpp;
client XOR 0x8c is the existing isolated AsyncPeer transport setting.
"""
import argparse
import asyncio
import hashlib
import json
from pathlib import Path
import struct
import time
import zlib


# Reviewed against ktmcore session/outgoing.cpp, pulse.cpp and entry.cpp:
# movement route, position report, empty map-ready, ordinary item-use (160:
# own role and bag DB IDs), stop and skill cast. CS_SprUseGoods.cs agrees.
# 50008 is numeric direction/position/action/start tick; 50011 is the numeric
# revive method. These are C2G_SpriteChangeAction and C2G_ClientRevive.
# 123 is SCMapChange/csmap_change: numeric role/gate/map/position/direction,
# result and attempt. Its gate=-1 reply to S162 is part of ordinary revival;
# retaining it distinguishes that reply from a normal journaled gate request.
CLIENT_PAYLOAD_COMMANDS = frozenset((107, 112, 123, 124, 150, 160, 413, 45009, 50008, 50011))
# session/remote.cpp, transition.cpp, world.cpp and timing ACK 613.
# 131 is SCModGoods (eight numeric bag-delta fields); 45015 is
# G2C_SpriteBuff (actor/skill/effect/start/duration/level/add-or-remove and
# server-generated property text). Reviewed GameServer c0f5a92 schemas.
# 119 is MonsterRealiveData (eight integers, own HP at field 6); 166 is
# SpriteLifeChangeData (seven integers); 183 is only the ASCII actor ID;
# 50007 is G2C_SpriteChangeAction (five integers). This retains actual
# death/revive/posture/vitals evidence without the free-text 50010 dialog.
# Do not include login/role snapshots or arbitrary chat packets.
# 122 identifies a source monster actor; 147 is its owned ground pack.
# 130 is typed bag addition (including item properties), 148 its removal
# recipient, and 150 echoes own role + requested GoodsID (not a bag DB ID).
# 122/130/147 may be compressed; the independent Oracle inflates them with
# the same reviewed size bound. No login or player profile is retained.
SERVER_PAYLOAD_COMMANDS = frozenset((107, 119, 122, 123, 130, 131, 138, 147, 148, 150, 162, 166, 183, 413, 613,
                                     45009, 45014, 45015, 45019, 45022, 50007))


class FrameAudit:
    def __init__(self, client):
        self.client = client
        self.pending = bytearray()

    def feed(self, chunk):
        for cmd, payload, _ in self.frames(chunk):
            if self.client or cmd in SERVER_PAYLOAD_COMMANDS:
                yield cmd, payload

    def frames(self, chunk):
        """Validated complete frame boundaries; never expose login/header bytes."""
        self.pending.extend(bytes(x ^ 0x8c for x in chunk) if self.client else chunk)
        while len(self.pending) >= 4:
            size = struct.unpack_from('<I', self.pending)[0]
            if not (7 if self.client else 2) <= size <= 131071:
                raise RuntimeError('invalid QA wire frame length')
            if len(self.pending) < size + 4:
                break
            frame = bytes(self.pending[:size+4]); del self.pending[:size+4]
            cmd = struct.unpack_from('<H', frame, 4)[0]
            if self.client:
                if ((zlib.crc32(frame[7:]) % 255) ^ (cmd % 255)) != frame[6]:
                    raise RuntimeError('invalid QA client frame checksum')
                # Never retain token/login/role creation or other arbitrary data.
                payload = frame[11:].hex() if cmd in CLIENT_PAYLOAD_COMMANDS else None
            else:
                payload = frame[6:].hex() if cmd in SERVER_PAYLOAD_COMMANDS else None
            yield cmd, payload, len(frame)


class ClientReset(Exception):
    """The bot closed its socket with server bytes still unread, so TCP sent RST."""


async def serve(output, ready, *, upstream_port=23011, drop_first_move=False, fault_output=None):
    if type(drop_first_move) is not bool or drop_first_move != (fault_output is not None):
        raise ValueError('QA drop-first-move and a separate fault output must be explicit together')
    if fault_output is not None:
        fault_output = Path(fault_output)
        if fault_output.exists() or fault_output.resolve() in (output.resolve(), ready.resolve()):
            raise ValueError('QA fault output must be a fresh separate artifact')
    seq = connection = 0
    dropped = False
    with output.open('x', buffering=1) as audit:
        def emit(conn, kind, **fields):
            nonlocal seq
            seq += 1
            record = {'seq':seq,'conn':conn,'kind':kind,'mono_ns':time.monotonic_ns(),**fields}
            audit.write(json.dumps(record,separators=(',',':'))+'\n')
            return record

        async def handle(client_reader, client_writer):
            nonlocal connection
            connection += 1; conn = connection; emit(conn,'open')
            upstream_writer = None
            closing = {}
            try:
                upstream_reader, upstream_writer = await asyncio.open_connection('127.0.0.1',upstream_port)
                async def pump(reader, writer, from_client):
                    nonlocal dropped
                    parser = FrameAudit(from_client)
                    original = bytearray() if from_client and drop_first_move else None
                    while True:
                        try:
                            data = await reader.read(32768)
                        except ConnectionError as exc:
                            if not from_client: raise
                            if parser.pending:
                                raise RuntimeError('truncated QA wire frame at reset') from exc
                            raise ClientReset from exc
                        if not data:
                            break
                        if original is None:
                            for cmd, payload in parser.feed(data):
                                emit(conn,'C' if from_client else 'S',cmd=cmd,
                                     **({'hex':payload} if payload is not None else {}))
                            writer.write(data)
                        else:
                            # Only the opt-in fault path buffers full frames.
                            # Forward the original encoded bytes, never rebuild
                            # checksum/timing/auth fields from parsed values.
                            original.extend(data); forwarded = bytearray()
                            for cmd, payload, size in parser.frames(data):
                                frame = bytes(original[:size]); del original[:size]
                                record = emit(conn,'C',cmd=cmd,
                                              **({'hex':payload} if payload is not None else {}))
                                if cmd == 107 and not dropped:
                                    dropped = True
                                    fault = {'schema':1,'action':'DROP_FORWARD','cmd':107,
                                        'capture_boundary':'client_to_relay_receive','forwarded':False,
                                        'seq':record['seq'],'conn':conn,'mono_ns':record['mono_ns'],
                                        'capture_record_sha256':hashlib.sha256((json.dumps(record,separators=(',',':'))+'\n').encode()).hexdigest(),
                                        'payload_sha256':hashlib.sha256(bytes.fromhex(payload)).hexdigest(),
                                        'wire_frame_sha256':hashlib.sha256(frame).hexdigest()}
                                    with fault_output.open('x') as stream:
                                        stream.write(json.dumps(fault,indent=2)+'\n')
                                else:
                                    forwarded.extend(frame)
                            if forwarded:
                                writer.write(forwarded)
                        try:
                            await writer.drain()
                        except ConnectionError as exc:
                            if from_client: raise
                            raise ClientReset from exc
                    if parser.pending:
                        raise RuntimeError('truncated QA wire frame at EOF')
                tasks = [asyncio.create_task(pump(client_reader,upstream_writer,True)),
                         asyncio.create_task(pump(upstream_reader,client_writer,False))]
                done,pending = await asyncio.wait(tasks,return_when=asyncio.FIRST_COMPLETED)
                for task in pending: task.cancel()
                await asyncio.gather(*pending,return_exceptions=True)
                failures = [task.exception() for task in done if task.exception()]
                # A reset by the bot is its own close; any other failure stays an error.
                for failure in failures:
                    if not isinstance(failure, ClientReset): raise failure
                if failures: closing = {'client_reset':True}
            except Exception as exc:
                # Exception text may include connection internals; no payload.
                emit(conn,'error',error=type(exc).__name__)
            finally:
                for writer in (client_writer,upstream_writer):
                    if writer:
                        writer.close()
                        try: await writer.wait_closed()
                        except (ConnectionError,OSError): pass
                emit(conn,'close',**closing)

        server=await asyncio.start_server(handle,'127.0.0.1',0,limit=262144)
        ready.write_text(str(server.sockets[0].getsockname()[1])+'\n')
        async with server: await server.serve_forever()


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--ready',type=Path,required=True)
    p.add_argument('--qa-drop-first-move',action='store_true',help='isolated loopback QA only: do not forward the first complete client C107')
    p.add_argument('--fault-output',type=Path,default=None,help='fresh separate drop artifact; required only with --qa-drop-first-move')
    args=p.parse_args()
    asyncio.run(serve(args.output,args.ready,drop_first_move=args.qa_drop_first_move,fault_output=args.fault_output))
