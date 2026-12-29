// All test credentials are synthetic. Keys live only in this process.
const crypto = require('node:crypto')
const { privateKey, publicKey } = crypto.generateKeyPairSync('rsa', { modulusLength: 2048 })
const pub = { ...publicKey.export({format:'jwk'}), kid:'mock-key', alg:'RS256', use:'sig', key_ops:['verify'] }
const timestamp = Math.floor(Date.now()/1000)
const claims = {iss:'https://auth.openai.com',iat:timestamp-10,exp:timestamp+300,sub:'test-user',aud:'oaiapp_mock',nonce:'mock-nonce'}
const header = {alg:'RS256',typ:'JWT',kid:pub.kid}
const encode = value => Buffer.from(JSON.stringify(value)).toString('base64url')
function token(data, h=header) {
    const body = encode(h)+'.'+encode(data)
    const sig = crypto.sign('sha256',Buffer.from(body),privateKey)
    return body+'.'+sig.toString('base64url')
}
function test(name,want,value,keys=[pub]) {
    console.log(JSON.stringify({case:name,want,token:value,jwks:{keys}}))
}
test('full',true,token(claims))
test('singleton aud',true,token({...claims,aud:[claims.aud]}))
test('multi aud',true,token({...claims,aud:[claims.aud,'other'],azp:claims.aud}))
for (const [label, patch] of Object.entries({
    expired:{exp:timestamp-1}, notyet:{nbf:timestamp+200}, issuedLater:{iat:timestamp+120},
    noIat:{iat:undefined}, noExpiry:{exp:undefined}, noSub:{sub:''}, badSid:{sid:false}, badSub:{sub:' '},
    wrongIssuer:{iss:'https://example.test'}, wrongAudience:{aud:'other'}, wrongAzp:{azp:'other'},
    otherNonce:{nonce:'different'}, noNonce:{nonce:undefined}, badTime:{exp:'300'}
})) test(label,false,token({...claims,...patch}))
test('bad signature',false,token(claims).replace(/\.([^.])([^.]+)$/,(_,initial,rest)=>'.'+(initial==='A'?'B':'A')+rest))
test('unknown key',false,token(claims),[])
test('ambiguous key',false,token(claims),[pub,pub])
test('not signing key',false,token(claims),[{...pub,use:'enc'}])
test('wrong type',false,token(claims),[{...pub,kty:'EC'}])
test('unsupported algorithm',false,token(claims,{...header,alg:'PS256'}))
test('invalid format',false,'test')
