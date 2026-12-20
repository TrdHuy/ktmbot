"""QA trace regressions: safe payload selection and unchanged TCP transport."""
import asyncio
import contextlib
import hashlib
import json
from pathlib import Path
import socket
import struct
import tempfile
import time
import unittest
import zlib

from wire_money_audit import FrameAudit, serve


# Source-shaped numeric packets: C2G_ClientRevive, C2G_SpriteChangeAction,
# MonsterRealiveData, SpriteLifeChangeData, G2C_SpriteChangeAction. Death is
# the server's ASCII RoleID, not a dialog or a role/account snapshot.
RECOVERY_CLIENT_PACKETS = ((50011, b'\x08\x01'),
                           (50008, b'\x08\x02\x10\x78\x18\x64\x20\x08\x28\x7b'))
# The same numeric SCMapChange schema carries both forced gate=-1 and
# ordinary gate=5 requests. Signed int32 -1 occupies ten protobuf bytes.
MAP_REQUEST_PACKETS = ((123, b'\x08\x07\x10' + b'\xff' * 9 + b'\x01\x18\x0b\x20\x28\x28\x3c'),
                       (123, b'\x08\x07\x10\x05\x18\x16\x20\x50\x28\x3c\x40\x01'))
RECOVERY_SERVER_PACKETS = ((183, b'7'),
                           (119, b'\x08\x07\x10\x78\x18\x64\x20\x02\x28\x01\x30\x14\x38\x14\x40\x14'),
                           (166, b'\x08\x07\x10\x50\x18\x50\x20\x50\x28\x64\x30\x64\x38\x64'),
                           (50007, b'\x08\x07\x10\x02\x18\x78\x20\x64\x28\x08'))


def client_frame(command, payload=b''):
    tail = struct.pack('<I', 0xA1B2C3D4) + payload
    checksum = (zlib.crc32(tail) % 255) ^ (command % 255)
    frame = struct.pack('<IHB', len(tail) + 3, command, checksum) + tail
    return bytes(b ^ 0x8c for b in frame)


def server_frame(command, payload=b''):
    return struct.pack('<IH', len(payload) + 2, command) + payload


class FrameAuditTest(unittest.TestCase):
    def test_client_movement_and_cast_at_every_fragment_boundary(self):
        packets = [(107, b'route'), (112, b'position'), (124, b''), (160, b'\x08\x07\x10\x0b'),
                   (413, b'stop'), (45009, b'cast'), *RECOVERY_CLIENT_PACKETS, *MAP_REQUEST_PACKETS]
        wire = b''.join(client_frame(cmd, data) for cmd, data in packets)
        expected = [(cmd, data.hex()) for cmd, data in packets]
        # TCP may split inside length, CRC, ticks or payload; it may also
        # coalesce all commands. The frame header/ticks are never retained.
        for cut in range(len(wire) + 1):
            with self.subTest(cut=cut):
                parser = FrameAudit(True)
                actual = list(parser.feed(wire[:cut])) + list(parser.feed(wire[cut:]))
                self.assertEqual(actual, expected)
                self.assertFalse(parser.pending)

    def test_server_movement_money_and_combat_bytewise(self):
        commands = (107, 119, 123, 131, 138, 162, 166, 183, 413, 613,
                    45009, 45014, 45015, 45019, 45022, 50007)
        wire = b''.join(server_frame(cmd, struct.pack('<H', cmd)) for cmd in commands)
        parser = FrameAudit(False)
        actual = []
        for value in wire:
            actual.extend(parser.feed(bytes((value,))))
        self.assertEqual(actual, [(cmd, struct.pack('<H', cmd).hex()) for cmd in commands])
        self.assertFalse(parser.pending)

    def test_ground_loot_source_and_receipts_preserve_fragmented_bytes(self):
        # Literal numeric monster/pack rows; zlib stays byte-exact here and is
        # validated/inflated by the independent saved-data Oracle.
        packets = [(122, zlib.compress(b'\x08\x65\x58\x99\x11')),
                   (147, zlib.compress(b'\x08\x07\x10\xad\x02\x28\xf5\x03\x48\x01')),
                   (130, zlib.compress(b'\x08\x07\x10\xf1\x2e\x18\xf5\x03\x28\x01')),
                   (148, b'301:7'), (150, b'7:501')]
        wire = b''.join(server_frame(cmd, data) for cmd, data in packets)
        for cut in range(len(wire) + 1):
            parser = FrameAudit(False)
            self.assertEqual(list(parser.feed(wire[:cut])) + list(parser.feed(wire[cut:])),
                             [(cmd, data.hex()) for cmd, data in packets])
            self.assertFalse(parser.pending)
        wire = client_frame(150, b'7:301:501')
        for cut in range(len(wire) + 1):
            parser = FrameAudit(True)
            self.assertEqual(list(parser.feed(wire[:cut])) + list(parser.feed(wire[cut:])),
                             [(150, b'7:301:501'.hex())])
        self.assertEqual(list(FrameAudit(True).feed(b''.join(client_frame(cmd, data)
                         for cmd, data in packets if cmd != 150))),
                         [(cmd, None) for cmd, _ in packets if cmd != 150])

    def test_recovery_payloads_preserve_numeric_fields_and_are_directional(self):
        for from_client, packets, encode in ((True, RECOVERY_CLIENT_PACKETS, client_frame),
                                             (False, RECOVERY_SERVER_PACKETS, server_frame)):
            wire = b''.join(encode(cmd, payload) for cmd, payload in packets)
            expected = [(cmd, payload.hex()) for cmd, payload in packets]
            for cut in range(len(wire) + 1):
                with self.subTest(client=from_client, cut=cut):
                    parser = FrameAudit(from_client)
                    self.assertEqual(list(parser.feed(wire[:cut])) + list(parser.feed(wire[cut:])), expected)
                    self.assertFalse(parser.pending)
        # Server confirmations do not authorize arbitrary client payloads,
        # nor do the outbound methods authorize server payload capture.
        self.assertEqual(list(FrameAudit(True).feed(b''.join(
            client_frame(cmd, payload) for cmd, payload in RECOVERY_SERVER_PACKETS))),
            [(cmd, None) for cmd, _ in RECOVERY_SERVER_PACKETS])
        self.assertEqual(list(FrameAudit(False).feed(b''.join(
            server_frame(cmd, payload) for cmd, payload in RECOVERY_CLIENT_PACKETS))), [])

    def test_login_role_heartbeat_chat_and_unknown_payloads_are_redacted(self):
        # Only client command IDs survive. Server role snapshots (including
        # mini-role 110) and unknown payloads do not enter the evidence stream.
        commands = (23, 100, 101, 102, 103, 104, 105, 106, 110, 120, 688, 143, 159, 50010, 65535)
        secret = b'fake-auth-token-and-private-chat'
        client = b''.join(client_frame(cmd, secret) for cmd in commands)
        server = b''.join(server_frame(cmd, secret) for cmd in commands)
        self.assertEqual(list(FrameAudit(True).feed(client)), [(cmd, None) for cmd in commands])
        self.assertEqual(list(FrameAudit(False).feed(server)), [])

    def test_invalid_lengths_fail_closed(self):
        for from_client, lengths in ((True, (0, 6, 131072, 0xffffffff)),
                                     (False, (0, 1, 131072, 0xffffffff))):
            for length in lengths:
                with self.subTest(client=from_client, length=length):
                    header = struct.pack('<I', length)
                    if from_client:
                        header = bytes(b ^ 0x8c for b in header)
                    with self.assertRaisesRegex(RuntimeError, 'frame length'):
                        list(FrameAudit(from_client).feed(header))

    def test_corrupt_client_checksum_is_rejected_for_retained_and_redacted_commands(self):
        for command in (107, 123, 45009, 50008, 50011, 100):
            wire = bytearray(client_frame(command, b'payload'))
            wire[-1] ^= 1
            with self.subTest(command=command):
                with self.assertRaisesRegex(RuntimeError, 'checksum'):
                    list(FrameAudit(True).feed(wire))

    def test_incomplete_frame_does_not_produce_partial_payload(self):
        for from_client, frame in ((True, client_frame(107, b'route')),
                                   (False, server_frame(162, b'position'))):
            parser = FrameAudit(from_client)
            self.assertEqual(list(parser.feed(frame[:-1])), [])
            self.assertTrue(parser.pending)
            self.assertEqual(len(list(parser.feed(frame[-1:]))), 1)
            self.assertFalse(parser.pending)


class RelayTest(unittest.IsolatedAsyncioTestCase):
    async def test_explicit_fault_drops_only_first_complete_move_and_preserves_other_bytes(self):
        secret = b'fake-private-login-and-heartbeat'
        first = client_frame(107, b'\x08\x11\x10\x64\x18\x64\x20\x90\x03\x28\x64\x32\x0f100_100|400_100')
        second = client_frame(107, b'\x08\x11\x10\x64\x18\x64\x20\xa4\x03\x28\x64\x32\x0f100_100|420_100')
        third = client_frame(107, b'\x08\x11\x10\xa4\x03\x18\x64\x20\xb8\x03\x28\x64\x32\x0f420_100|440_100')
        login, heartbeat, ready_packet = client_frame(100,secret), client_frame(23,secret), client_frame(124)
        requests = [login+first+second+heartbeat+ready_packet, third+ready_packet]
        expected = [login+second+heartbeat+ready_packet, third+ready_packet]
        response = server_frame(104,secret)+server_frame(166,b'\x08\x11\x10\x64\x28\x64')
        loop = asyncio.get_running_loop()
        received = [loop.create_future(),loop.create_future()]
        closed = [asyncio.Event(),asyncio.Event()]
        count = 0

        async def upstream(reader,writer):
            nonlocal count
            index=count;count+=1
            try:
                data=await reader.readexactly(len(expected[index]))
                writer.write(response);await writer.drain()
                data += await reader.read()
                received[index].set_result(data)
            except Exception as error:
                if not received[index].done():received[index].set_exception(error)
            finally:
                writer.close();await writer.wait_closed();closed[index].set()

        server=await asyncio.start_server(upstream,'127.0.0.1',0)
        with tempfile.TemporaryDirectory(prefix='ktmbot-move-loss-') as folder:
            directory=Path(folder);output=directory/'wire.jsonl';ready=directory/'ready';fault=directory/'fault.json'
            relay=asyncio.create_task(serve(output,ready,upstream_port=server.sockets[0].getsockname()[1],
                                           drop_first_move=True,fault_output=fault))
            writers=[]
            try:
                async with asyncio.timeout(5):
                    while not ready.exists():await asyncio.sleep(.001)
                    frozen_fault=None
                    for index,request in enumerate(requests):
                        reader,writer=await asyncio.open_connection('127.0.0.1',int(ready.read_text()));writers.append(writer)
                        if index==0:
                            # The targeted frame is incomplete after the first
                            # write. The final byte is coalesced with unrelated
                            # frames and the next move, which must survive.
                            cut=len(login)+len(first)-1
                            writer.write(request[:cut]);await writer.drain();await asyncio.sleep(.01)
                            self.assertFalse(fault.exists())
                            writer.write(request[cut:])
                        else:writer.write(request)
                        await writer.drain()
                        self.assertEqual(await reader.readexactly(len(response)),response)
                        writer.close();await writer.wait_closed()
                        self.assertEqual(await received[index],expected[index])
                        await closed[index].wait()
                        while sum(json.loads(line)['kind']=='close' for line in output.read_text().splitlines())<index+1:
                            await asyncio.sleep(.001)
                        if index==0:frozen_fault=fault.read_bytes()
                        else:self.assertEqual(fault.read_bytes(),frozen_fault)
                raw=output.read_text();rows=[json.loads(line) for line in raw.splitlines()]
                moves=[row for row in rows if row.get('kind')=='C' and row.get('cmd')==107]
                self.assertEqual(len(moves),3)
                self.assertEqual([row['seq'] for row in rows],list(range(1,len(rows)+1)))
                self.assertEqual([row['mono_ns'] for row in rows],sorted(row['mono_ns'] for row in rows))
                self.assertNotIn('error',[row['kind'] for row in rows])
                self.assertEqual([row['conn'] for row in moves],[1,1,2])
                event=json.loads(fault.read_text())
                self.assertEqual(event['action'],'DROP_FORWARD');self.assertIs(event['forwarded'],False)
                self.assertEqual(event['capture_boundary'],'client_to_relay_receive')
                self.assertEqual((event['seq'],event['conn'],event['mono_ns']),
                                 (moves[0]['seq'],moves[0]['conn'],moves[0]['mono_ns']))
                self.assertEqual(event['payload_sha256'],hashlib.sha256(bytes.fromhex(moves[0]['hex'])).hexdigest())
                self.assertEqual(event['wire_frame_sha256'],hashlib.sha256(first).hexdigest())
                self.assertEqual(event['capture_record_sha256'],
                                 hashlib.sha256((raw.splitlines()[moves[0]['seq']-1]+'\n').encode()).hexdigest())
                self.assertEqual(moves[1]['hex'],list(FrameAudit(True).feed(second))[0][1])
                self.assertEqual(moves[2]['hex'],list(FrameAudit(True).feed(third))[0][1])
                for private in (secret.decode(),secret.hex()):
                    self.assertNotIn(private,raw);self.assertNotIn(private,fault.read_text())
                self.assertFalse(any(row.get('cmd')==104 and row['kind']=='S' for row in rows))
            finally:
                for writer in writers:writer.close();await writer.wait_closed()
                relay.cancel()
                with contextlib.suppress(asyncio.CancelledError):await relay
                server.close();await server.wait_closed()

    async def test_fault_opt_in_requires_a_fresh_separate_artifact(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);output=root/'wire';ready=root/'ready';fault=root/'fault'
            for options in ({'drop_first_move':True}, {'fault_output':fault},
                            {'drop_first_move':1,'fault_output':fault},
                            {'drop_first_move':True,'fault_output':output},
                            {'drop_first_move':True,'fault_output':ready}):
                with self.subTest(options=options),self.assertRaises(ValueError):
                    await serve(output,ready,**options)
                self.assertFalse(output.exists());self.assertFalse(ready.exists())
            fault.write_text('preserve')
            with self.assertRaises(ValueError):await serve(output,ready,drop_first_move=True,fault_output=fault)
            self.assertEqual(fault.read_text(),'preserve')

    async def test_loopback_preserves_bytes_and_records_monotonic_private_trace(self):
        secret = b'fake-token-not-for-evidence'
        request = (client_frame(100, secret) + client_frame(107, b'route') + client_frame(124)
                   + client_frame(160, b'\x08\x07\x10\x0b')
                   + b''.join(client_frame(cmd, data) for cmd, data in RECOVERY_CLIENT_PACKETS + MAP_REQUEST_PACKETS))
        response = (server_frame(104, secret) + server_frame(123, b'map')
                    + server_frame(45019, b'speed') + server_frame(138, b'7:0:30')
                    + server_frame(45015, b'\x08\x07\x10\xb4\x8d\x06\x38\x01')
                    + server_frame(131, b'\x18\x0b\x30\x03')
                    + b''.join(server_frame(cmd, data) for cmd, data in RECOVERY_SERVER_PACKETS))
        received = asyncio.get_running_loop().create_future()
        upstream_closed = asyncio.Event()

        async def upstream(reader, writer):
            try:
                received.set_result(await reader.readexactly(len(request)))
                writer.write(response[:3])
                await writer.drain()
                await asyncio.sleep(0)
                writer.write(response[3:])
                await writer.drain()
                await reader.read()
            finally:
                writer.close()
                await writer.wait_closed()
                upstream_closed.set()

        upstream_server = await asyncio.start_server(upstream, '127.0.0.1', 0)
        port = upstream_server.sockets[0].getsockname()[1]
        with tempfile.TemporaryDirectory(prefix='ktmbot-wire-test-') as directory:
            output, ready = Path(directory) / 'wire.jsonl', Path(directory) / 'ready'
            start = time.monotonic_ns()
            relay = asyncio.create_task(serve(output, ready, upstream_port=port))
            writer = None
            try:
                async with asyncio.timeout(5):
                    while not ready.exists():
                        await asyncio.sleep(.001)
                    reader, writer = await asyncio.open_connection('127.0.0.1', int(ready.read_text()))
                    for chunk in (request[:1], request[1:9], request[9:]):
                        writer.write(chunk)
                        await writer.drain()
                        await asyncio.sleep(0)
                    self.assertEqual(await received, request)
                    self.assertEqual(await reader.readexactly(len(response)), response)
                    writer.close()
                    await writer.wait_closed()
                    await upstream_closed.wait()
                    while not any(json.loads(line)['kind'] == 'close'
                                  for line in output.read_text().splitlines()):
                        await asyncio.sleep(.001)
                end = time.monotonic_ns()
                raw = output.read_text()
                rows = [json.loads(line) for line in raw.splitlines()]
                self.assertEqual([r['seq'] for r in rows], list(range(1, len(rows) + 1)))
                stamps = [r['mono_ns'] for r in rows]
                self.assertTrue(all(isinstance(t, int) and start <= t <= end for t in stamps))
                self.assertEqual(stamps, sorted(stamps))
                self.assertEqual({r['conn'] for r in rows}, {1})
                self.assertEqual([r['kind'] for r in rows].count('open'), 1)
                self.assertEqual([r['kind'] for r in rows].count('close'), 1)
                self.assertNotIn('error', [r['kind'] for r in rows])
                actual = [(r['kind'], r['cmd'], r.get('hex')) for r in rows if 'cmd' in r]
                self.assertEqual(actual, [('C', 100, None), ('C', 107, b'route'.hex()),
                                          ('C', 124, ''), ('C', 160, '0807100b'),
                                          *[('C', cmd, data.hex()) for cmd, data in RECOVERY_CLIENT_PACKETS + MAP_REQUEST_PACKETS],
                                          ('S', 123, b'map'.hex()),
                                          ('S', 45019, b'speed'.hex()), ('S', 138, b'7:0:30'.hex()),
                                          ('S', 45015, '080710b48d063801'), ('S', 131, '180b3003'),
                                          *[('S', cmd, data.hex()) for cmd, data in RECOVERY_SERVER_PACKETS]])
                self.assertNotIn(secret.decode(), raw)
                self.assertNotIn(secret.hex(), raw)
            finally:
                if writer is not None:
                    writer.close()
                    await writer.wait_closed()
                relay.cancel()
                with contextlib.suppress(asyncio.CancelledError):
                    await relay
                upstream_server.close()
                await upstream_server.wait_closed()

    async def test_bot_reset_is_a_close_and_server_reset_or_cut_frame_is_an_error(self):
        # A bot reload closes its socket with server bytes unread, so TCP sends RST.
        def reset(writer):
            writer.get_extra_info('socket').setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack('ii', 1, 0))
            writer.transport.abort()
        for case, expected in (('bot', ['C', 'close']), ('bot-cut', ['C', 'error', 'close']), ('server', ['C', 'error', 'close'])):
            with self.subTest(case), tempfile.TemporaryDirectory(prefix='ktmbot-wire-test-') as directory:
                request = client_frame(107, b'route') + (client_frame(124)[:3] if case == 'bot-cut' else b'')
                seen = asyncio.Event()

                async def upstream(reader, writer):
                    await reader.readexactly(len(request))
                    if case == 'server': reset(writer)
                    seen.set()
                    with contextlib.suppress(ConnectionError): await reader.read()
                    writer.close()

                server = await asyncio.start_server(upstream, '127.0.0.1', 0)
                output, ready = Path(directory) / 'wire.jsonl', Path(directory) / 'ready'
                relay = asyncio.create_task(serve(output, ready, upstream_port=server.sockets[0].getsockname()[1]))
                try:
                    async with asyncio.timeout(5):
                        while not ready.exists(): await asyncio.sleep(.001)
                        _, writer = await asyncio.open_connection('127.0.0.1', int(ready.read_text()))
                        writer.write(request); await writer.drain(); await seen.wait()
                        if case != 'server': reset(writer)
                        while not output.read_text().count('"close"'): await asyncio.sleep(.001)
                    rows = [json.loads(line) for line in output.read_text().splitlines()]
                    self.assertEqual([r['kind'] for r in rows], ['open', *expected])
                    self.assertEqual(rows[-1].get('client_reset', False), case == 'bot')
                finally:
                    writer.close(); relay.cancel(); server.close()
                    with contextlib.suppress(asyncio.CancelledError): await relay


if __name__ == '__main__':
    unittest.main()
