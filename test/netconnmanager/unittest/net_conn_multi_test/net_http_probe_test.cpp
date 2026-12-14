/*
 * Copyright (c) 2023 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <gtest/gtest.h>

#ifdef GTEST_API_
#define private public
#endif
#include "net_http_client.h"
#include "net_http_probe.h"
#include "net_http_probe_result.h"
#include "net_link_info.h"
#include "net_manager_constants.h"
#include "net_proxy_userinfo.h"
#include "portal_capability.h"

namespace OHOS {
namespace NetManagerStandard {
namespace {
using namespace testing::ext;
constexpr int32_t TEST_NETID = 999;
constexpr const char *TEST_PROXY_HOST = "testHttpProxy";
constexpr const char *TEST_STRING = "testString";
constexpr const char *TEST_HTTP_URL = "http://connectivitycheck.platform.hicloud.com/generate_204";
constexpr const char *TEST_HTTPS_URL = "https://connectivitycheck.platform.hicloud.com/generate_204";

class NetHttpProbeTest : public testing::Test {
public:
    static void SetUpTestCase();
    static void TearDownTestCase();
    void SetUp();
    void TearDown();
    static inline std::shared_ptr<NetHttpProbe> instance_ = nullptr;
};

void NetHttpProbeTest::SetUpTestCase()
{
    instance_ = std::make_shared<NetHttpProbe>(TEST_NETID, NetBearType::BEARER_DEFAULT, NetLinkInfo(), PROBE_HTTP);
}

void NetHttpProbeTest::TearDownTestCase() {}

void NetHttpProbeTest::SetUp() {}

void NetHttpProbeTest::TearDown() {}

HWTEST_F(NetHttpProbeTest, SendProbeTest001, TestSize.Level1)
{
    instance_->GetHttpProbeResult();
    instance_->GetHttpsProbeResult();
    HttpProxy httpProxy = {TEST_PROXY_HOST, 0, {}};
    NetLinkInfo info;
    instance_->netLinkInfo_ = info;
    instance_->UpdateGlobalHttpProxy(httpProxy);
    /* A combined probe type performs no transfer and keeps failing fast. */
    int32_t ret = instance_->SendProbe(PROBE_HTTP_HTTPS, TEST_HTTP_URL, TEST_HTTPS_URL);
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
}

HWTEST_F(NetHttpProbeTest, NetHttpProbeBranchTest001, TestSize.Level1)
{
    std::string domain = "";
    std::string result = instance_->GetAddrInfo(domain);
    ASSERT_TRUE(result.empty());

    NetHttp::HttpRequest request;
    bool ret = instance_->AppendResolve(request, domain, TEST_STRING, 0);
    ASSERT_FALSE(ret);

    ret = instance_->AppendResolve(request, TEST_STRING, TEST_STRING, 0);
    ASSERT_TRUE(ret);
    ASSERT_EQ(request.resolves.size(), 1);

    bool useProxy = true;
    ret = instance_->SendDnsProbe(ProbeType::PROBE_HTTPS, TEST_STRING, request, useProxy);
    ASSERT_TRUE(ret);

    useProxy = false;
    ret = instance_->SendDnsProbe(ProbeType::PROBE_HTTPS, TEST_STRING, request, useProxy);
    ASSERT_FALSE(ret);

    instance_->ipAddrList_ = "192.168.1.1";
    ret = instance_->SendDnsProbe(ProbeType::PROBE_HTTPS, TEST_STRING, request, useProxy);
    instance_->ipAddrList_ = "";
    ASSERT_TRUE(ret);
}

HWTEST_F(NetHttpProbeTest, ExtractDomainFormUrl001, TestSize.Level1)
{
    std::string url = "";

    std::string ret = instance_->ExtractDomainFormUrl(url);
    EXPECT_EQ(ret, std::string());
    ret = instance_->ExtractDomainFormUrl(TEST_STRING);
    EXPECT_EQ(ret, TEST_STRING);
}

HWTEST_F(NetHttpProbeTest, BuildHttpRequest001, TestSize.Level1)
{
    ProbeType probeType = ProbeType::PROBE_HTTP_HTTPS;
    NetHttp::HttpRequest request;
    std::string url = "";

    bool ret = instance_->BuildHttpRequest(probeType, url, request);
    ASSERT_FALSE(ret);
    ret = instance_->BuildHttpRequest(ProbeType::PROBE_HTTP, url, request);
    ASSERT_FALSE(ret);

    /* Skip DNS resolution with a preset address list, no network needed. */
    instance_->ipAddrList_ = "192.168.1.1";
    ret = instance_->BuildHttpRequest(ProbeType::PROBE_HTTP, TEST_HTTPS_URL, request);
    instance_->ipAddrList_ = "";
    ASSERT_TRUE(ret);
    EXPECT_EQ(request.url, TEST_HTTPS_URL);
    EXPECT_EQ(request.method, NetHttp::HttpMethod::GET);
    EXPECT_EQ(request.bindInterface, std::string());
    EXPECT_FALSE(request.resolves.empty());
}

HWTEST_F(NetHttpProbeTest, SetProxyOptionTest001, TestSize.Level1)
{
    ProbeType probeType = ProbeType::PROBE_HTTP;
    NetHttp::HttpRequest request;
    HttpProxy httpProxy = {"", 0, {}};
    bool useHttpProxy = true;
    instance_->defaultUseGlobalHttpProxy_ = true;

    instance_->UpdateGlobalHttpProxy(httpProxy);
    bool ret = instance_->SetProxyOption(probeType, request, useHttpProxy);
    ASSERT_TRUE(ret);
    ASSERT_FALSE(useHttpProxy);

    /* Non wifi/ethernet networks never probe through a proxy. */
    ret = instance_->SetProxyOption(ProbeType::PROBE_HTTPS, request, useHttpProxy);
    ASSERT_TRUE(ret);
    ASSERT_FALSE(useHttpProxy);

    /* On wifi an unresolvable proxy host fails the whole probe setup. */
    instance_->netBearType_ = NetBearType::BEARER_WIFI;
    httpProxy = {"httpProxy", 0, {}};
    instance_->UpdateGlobalHttpProxy(httpProxy);
    ret = instance_->SetProxyOption(probeType, request, useHttpProxy);
    instance_->netBearType_ = NetBearType::BEARER_DEFAULT;
    ASSERT_FALSE(ret);
}

HWTEST_F(NetHttpProbeTest, SendDnsProbeTest001, TestSize.Level1)
{
    bool useProxy = false;
    NetHttp::HttpRequest request;
    bool ret = instance_->SendDnsProbe(ProbeType::PROBE_HTTP, "", request, useProxy);
    ASSERT_FALSE(ret);

    ret = instance_->SendDnsProbe(ProbeType::PROBE_HTTPS, TEST_STRING, request, useProxy);
    ASSERT_FALSE(ret);
}

HWTEST_F(NetHttpProbeTest, ExecuteProbe001, TestSize.Level1)
{
    /* Connection refused on the loopback keeps this network independent. */
    instance_->ipAddrList_ = "127.0.0.1";
    NetHttpProbeResult result;
    bool ret = instance_->ExecuteProbe(ProbeType::PROBE_HTTP, "http://127.0.0.1:1/generate_204", result);
    instance_->ipAddrList_ = "";
    ASSERT_TRUE(ret);
    /* A failed transfer historically maps to response code 0. */
    EXPECT_EQ(result.GetCode(), 0);

    PortalResponse resp;
    ret = instance_->NetDetection("", resp);
    ASSERT_FALSE(ret);
    ret = instance_->NetDetection(std::string(MAX_URL_LEN + 1, 'a'), resp);
    ASSERT_FALSE(ret);
    ret = instance_->NetDetection("http://127.0.0.1:1/portal", resp);
    ASSERT_FALSE(ret);
}

HWTEST_F(NetHttpProbeTest, LoadProxyTest001, TestSize.Level1)
{
    instance_->defaultUseGlobalHttpProxy_ = true;
    HttpProxy httpProxy = {"httpProxy", 0, {}};
    std::string proxyHost = "proxyHost";
    int32_t proxyPort = 0;

    instance_->UpdateGlobalHttpProxy(httpProxy);
    bool ret = instance_->LoadProxy(proxyHost, proxyPort);
    ASSERT_TRUE(ret);

    instance_->defaultUseGlobalHttpProxy_ = false;
    NetLinkInfo netLinkInfo;
    netLinkInfo.httpProxy_ = {"127.0.0.1", 80, {"localhost"}};
    instance_->netLinkInfo_ = netLinkInfo;
    ret = instance_->LoadProxy(proxyHost, proxyPort);
    ASSERT_TRUE(ret);
    instance_->netLinkInfo_ = NetLinkInfo();
}

HWTEST_F(NetHttpProbeTest, FillProxyUserInfoTest001, TestSize.Level1)
{
    HttpProxy httpProxy = {"127.0.0.1", 8080, {}};
    SecureData username;
    username.append("testuser", strlen("testuser"));
    SecureData password;
    password.append("testpass", strlen("testpass"));
    httpProxy.SetUserName(username);
    httpProxy.SetPassword(password);
    NetProxyUserinfo::GetInstance().SaveHttpProxyHostPass(httpProxy);
    NetHttp::HttpProxyConfig proxyConfig;
    instance_->FillProxyUserInfo(proxyConfig);
    EXPECT_EQ(proxyConfig.username, "testuser");
    EXPECT_EQ(proxyConfig.password, "testpass");
}

HWTEST_F(NetHttpProbeTest, FillProxyUserInfoTest002, TestSize.Level1)
{
    /* Seed the persistent store with a known row first so this test does not
     * depend on state left by other tests or by previous runs on the device. */
    HttpProxy seedProxy = {"127.0.0.1", 8080, {}};
    SecureData seedUser;
    seedUser.append("seeduser", strlen("seeduser"));
    SecureData seedPass;
    seedPass.append("seedpass", strlen("seedpass"));
    seedProxy.SetUserName(seedUser);
    seedProxy.SetPassword(seedPass);
    NetProxyUserinfo::GetInstance().SaveHttpProxyHostPass(seedProxy);
    /* A partial save (username without password) is specified as a no-op: the
     * previously stored row must survive untouched. */
    HttpProxy httpProxy = {"127.0.0.1", 8080, {}};
    SecureData username;
    username.append("testuser", strlen("testuser"));
    httpProxy.SetUserName(username);
    NetProxyUserinfo::GetInstance().SaveHttpProxyHostPass(httpProxy);
    NetHttp::HttpProxyConfig proxyConfig;
    instance_->FillProxyUserInfo(proxyConfig);
    EXPECT_EQ(proxyConfig.username, "seeduser");
    EXPECT_EQ(proxyConfig.password, "seedpass");
}

/**
 * @tc.number: NetHttpProbeResultCapabilityTest001
 * @tc.name: Test NetHttpProbeResult capability constructor and capability comparison
 * @tc.desc: Verify the capability constructor stores fields retrievable via GetCapability,
 *           portal results compare equal only when redirect url and capability both match,
 *           and operator= copies the capability.
 */
HWTEST_F(NetHttpProbeTest, NetHttpProbeResultCapabilityTest001, TestSize.Level1)
{
    PortalCapability capability;
    capability.multiDeviceNoAuth = true;
    capability.maxDevicesPerAccount = 3;
    capability.authByAtomicService = true;
    capability.atomicServiceUrl = "https://example.com/atomic";
    NetHttpProbeResult portalResult(302, "http://portal.example.com", capability);
    EXPECT_TRUE(portalResult.IsNeedPortal());
    EXPECT_TRUE(portalResult.GetCapability().HasMultiDeviceCapability());
    EXPECT_EQ(portalResult.GetCapability().maxDevicesPerAccount, 3);
    EXPECT_EQ(portalResult.GetCapability().atomicServiceUrl, "https://example.com/atomic");

    /* Both portal results share the redirect url and the capability. */
    NetHttpProbeResult sameResult(302, "http://portal.example.com", capability);
    EXPECT_TRUE(portalResult == sameResult);
    EXPECT_FALSE(portalResult != sameResult);

    /* Same redirect url but a different capability breaks the portal equality. */
    PortalCapability different = capability;
    different.maxDevicesPerAccount = 5;
    NetHttpProbeResult diffResult(302, "http://portal.example.com", different);
    EXPECT_FALSE(portalResult == diffResult);
    EXPECT_TRUE(portalResult != diffResult);

    /* Assignment must carry the capability over. */
    NetHttpProbeResult assigned;
    assigned = portalResult;
    EXPECT_TRUE(assigned == portalResult);
    EXPECT_EQ(assigned.GetCapability().atomicServiceUrl, "https://example.com/atomic");
}

/**
 * @tc.number: ParsePortalCapabilityEdgeTest001
 * @tc.name: Test ParsePortalCapability with malformed fastAuth script bodies
 * @tc.desc: Verify graceful false returns when the fastAuth tag lacks a close tag, lacks a
 *           json object before the close tag, holds a json end before json start, embeds
 *           unparsable json, or carries a data object without any capability keys.
 */
HWTEST_F(NetHttpProbeTest, ParsePortalCapabilityEdgeTest001, TestSize.Level1)
{
    constexpr const char *tagOpen = "<script type=\"application/json\" id=\"portal-fastAuth-data\">";
    PortalCapability parsed;
    /* FastAuth tag present but the close tag is truncated away. */
    EXPECT_FALSE(ParsePortalCapability(std::string(tagOpen) + "{\"data\":", parsed));
    /* No '}' in front of the close tag: jsonEnd cannot be located. */
    EXPECT_FALSE(ParsePortalCapability(std::string(tagOpen) + "{</script>", parsed));
    /* A '}' only before the tag: jsonEnd ends up before jsonStart. */
    EXPECT_FALSE(ParsePortalCapability(std::string("{\"x\":1}") + tagOpen + "{</script>", parsed));
    /* Extracted segment is not parsable json. */
    EXPECT_FALSE(ParsePortalCapability(std::string(tagOpen) + "{invalid}</script>", parsed));
    /* Data object exists but none of the four capability keys is present. */
    EXPECT_FALSE(
        ParsePortalCapability(std::string(tagOpen) + "{\"data\":{\"answer\":42}}</script>", parsed));
}

/**
 * @tc.number: ParsePortalCapabilityClampTest001
 * @tc.name: Test ParsePortalCapability clamp rules and atomicServiceUrl validation
 * @tc.desc: Verify negative or oversized maxDevicesPerAccount values are clamped to 0 and the
 *           upper limit, and an atomicServiceUrl is kept only when it is a string, https and
 *           within the length limit; multiDeviceNoAuth shadows the raw json value.
 */
HWTEST_F(NetHttpProbeTest, ParsePortalCapabilityClampTest001, TestSize.Level1)
{
    constexpr const char *tagOpen = "<script type=\"application/json\" id=\"portal-fastAuth-data\">";
    constexpr const char *tagClose = "</script>";
    PortalCapability parsed;

    /* Negative device count is clamped down to 0. */
    parsed = PortalCapability();
    EXPECT_TRUE(ParsePortalCapability(
        std::string(tagOpen) + "{\"data\":{\"multiDeviceNoAuth\":true,\"maxDevicesPerAccount\":-2}}" + tagClose,
        parsed));
    EXPECT_TRUE(parsed.multiDeviceNoAuth);
    EXPECT_EQ(parsed.maxDevicesPerAccount, 0);

    /* Oversized device count is clamped to the server-side limit. */
    parsed = PortalCapability();
    EXPECT_TRUE(ParsePortalCapability(
        std::string(tagOpen) + "{\"data\":{\"maxDevicesPerAccount\":99}}" + tagClose, parsed));
    EXPECT_EQ(parsed.maxDevicesPerAccount, 8);

    /* A non-string atomicServiceUrl is dropped. */
    parsed = PortalCapability();
    EXPECT_TRUE(ParsePortalCapability(
        std::string(tagOpen) + "{\"data\":{\"multiDeviceNoAuth\":true,\"atomicServiceUrl\":123}}" + tagClose,
        parsed));
    EXPECT_TRUE(parsed.atomicServiceUrl.empty());

    /* A non-https atomicServiceUrl is dropped. */
    parsed = PortalCapability();
    EXPECT_TRUE(ParsePortalCapability(
        std::string(tagOpen) +
            "{\"data\":{\"multiDeviceNoAuth\":true,\"atomicServiceUrl\":\"http://example.com/atomic\"}}" + tagClose,
        parsed));
    EXPECT_TRUE(parsed.atomicServiceUrl.empty());

    /* An https atomicServiceUrl beyond the length limit is dropped. */
    parsed = PortalCapability();
    EXPECT_TRUE(ParsePortalCapability(
        std::string(tagOpen) + "{\"data\":{\"multiDeviceNoAuth\":true,\"atomicServiceUrl\":\"https://" +
            std::string(1030, 'a') + "\"}}" + tagClose,
        parsed));
    EXPECT_TRUE(parsed.atomicServiceUrl.empty());

    /* The https scheme alone does not rescue an oversized url, but the other
     * capability fields are still parsed. */
    EXPECT_TRUE(parsed.multiDeviceNoAuth);
}

/**
 * @tc.number: ParsePortalCapabilityGarbageTest001
 * @tc.name: Test capability extraction immunity to junk containing braces
 * @tc.desc: Verify the extraction is brace-balanced: json followed by brace junk
 *           between the object end and the close tag or after the close tag must
 *           not corrupt the segment, braces inside string values must not
 *           truncate it, and an extracted json beyond the capability size limit
 *           is dropped as unsupported.
 */
HWTEST_F(NetHttpProbeTest, ParsePortalCapabilityGarbageTest001, TestSize.Level1)
{
    constexpr const char *tagOpen = "<script type=\"application/json\" id=\"portal-fastAuth-data\">";
    constexpr const char *tagClose = "</script>";
    PortalCapability parsed;

    /* Junk carrying '{'/'}' between the json end and the close tag must not
     * stretch the extracted segment (review example class). */
    parsed = PortalCapability();
    EXPECT_TRUE(ParsePortalCapability(
        std::string(tagOpen) + "{\"data\":{\"multiDeviceNoAuth\":true,\"maxDevicesPerAccount\":5}} <!-- {x} -->" +
            tagClose,
        parsed));
    EXPECT_TRUE(parsed.multiDeviceNoAuth);
    EXPECT_EQ(parsed.maxDevicesPerAccount, 5);

    /* Junk carrying '{'/'}' after the close tag (later DOM, inline styles). */
    parsed = PortalCapability();
    EXPECT_TRUE(ParsePortalCapability(std::string(tagOpen) +
                                          "{\"data\":{\"multiDeviceNoAuth\":true,\"maxDevicesPerAccount\":6}}" +
                                          tagClose + "<div style=\"x:{a}\">...</div>",
                                      parsed));
    EXPECT_EQ(parsed.maxDevicesPerAccount, 6);

    /* A brace inside a string value must not truncate the object. */
    parsed = PortalCapability();
    EXPECT_TRUE(ParsePortalCapability(
        std::string(tagOpen) +
            "{\"data\":{\"multiDeviceNoAuth\":true,\"atomicServiceUrl\":\"https://example.com/{userId}/atomic\"}}" +
            tagClose,
        parsed));
    EXPECT_EQ(parsed.atomicServiceUrl, "https://example.com/{userId}/atomic");

    /* The scheme comparison is case-insensitive; the original url is kept. */
    parsed = PortalCapability();
    EXPECT_TRUE(ParsePortalCapability(
        std::string(tagOpen) +
            "{\"data\":{\"multiDeviceNoAuth\":true,\"atomicServiceUrl\":\"HTTPS://example.com/atomic\"}}" + tagClose,
        parsed));
    EXPECT_EQ(parsed.atomicServiceUrl, "HTTPS://example.com/atomic");

    /* An extracted json beyond the capability json size limit is dropped. */
    parsed = PortalCapability();
    EXPECT_FALSE(ParsePortalCapability(std::string(tagOpen) + "{\"data\":{\"maxDevicesPerAccount\":5,\"pad\":\"" +
                                           std::string(1024 * 1024, 'a') + "\"}}" + tagClose,
                                       parsed));
}

/* Build a meta refresh body from a complete content value. attrQuote selects
 * the quote character around the content attribute so that both the double and
 * single quoted HTML forms can be exercised through the same entry point. */
std::string BuildMetaRefreshBodyRaw(const std::string &content, char attrQuote = '"')
{
    const std::string quote(1, attrQuote);
    return "<html><head><meta http-equiv=\"refresh\" content=" + quote + content + quote + "></head></html>";
}

std::string BuildMetaRefreshBody(const std::string &refreshUrl)
{
    return BuildMetaRefreshBodyRaw("0;url=" + refreshUrl);
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlAbsoluteHttpReturnsSame, TestSize.Level1)
{
    /* An absolute http refresh url is used verbatim, ignoring the probe base url. */
    const std::string body = BuildMetaRefreshBody("http://portal.example.com/login");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1/generate_204");
    EXPECT_EQ(ret, "http://portal.example.com/login");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlAbsoluteHttpsReturnsSame, TestSize.Level1)
{
    /* An absolute https refresh url is used verbatim, ignoring the probe base url. */
    const std::string body = BuildMetaRefreshBody("https://portal.example.com/login");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1/generate_204");
    EXPECT_EQ(ret, "https://portal.example.com/login");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlUpperCaseHttpReturnsSame, TestSize.Level1)
{
    /* Scheme matching is case-insensitive: an upper-case http url is still an
     * absolute address and must be returned verbatim, not joined as relative. */
    const std::string body = BuildMetaRefreshBody("HTTP://portal.example.com/login");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1/generate_204");
    EXPECT_EQ(ret, "HTTP://portal.example.com/login");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlUpperCaseHttpsReturnsSame, TestSize.Level1)
{
    /* Scheme matching is case-insensitive: an upper-case https url is still an
     * absolute address and must be returned verbatim, not joined as relative. */
    const std::string body = BuildMetaRefreshBody("HTTPS://portal.example.com/login");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1/generate_204");
    EXPECT_EQ(ret, "HTTPS://portal.example.com/login");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlRootRelativeJoinsAuthority, TestSize.Level1)
{
    /* A root-relative refresh url is joined to the base url scheme and authority. */
    const std::string body = BuildMetaRefreshBody("/portal/index.html");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1:8080/generate_204");
    EXPECT_EQ(ret, "http://10.0.0.1:8080/portal/index.html");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlRootRelativeIgnoresBaseQuery, TestSize.Level1)
{
    /* Only the scheme and authority of the base url are reused for a root-relative
     * refresh url; the base query must not leak into the authority. */
    const std::string body = BuildMetaRefreshBody("/portal/index.html");
    std::string ret = instance_->ResolvePortalRefreshUrl(
        body, "http://10.0.0.1:8080?r=a/b");
    EXPECT_EQ(ret, "http://10.0.0.1:8080/portal/index.html");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlPathRelativeJoinsBaseDirectory, TestSize.Level1)
{
    /* A path-relative refresh url is resolved against the base url directory. */
    const std::string body = BuildMetaRefreshBody("login.html");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1:8080/path/generate_204");
    EXPECT_EQ(ret, "http://10.0.0.1:8080/path/login.html");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlPathRelativeIgnoresBaseQuery, TestSize.Level1)
{
    /* A '/' inside the base url query must not be treated as the directory
     * separator; the refresh url is resolved against the base path only. */
    const std::string body = BuildMetaRefreshBody("login.html");
    std::string ret = instance_->ResolvePortalRefreshUrl(
        body, "http://10.0.0.1:8080/path/generate_204?r=a/b");
    EXPECT_EQ(ret, "http://10.0.0.1:8080/path/login.html");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlPathRelativeIgnoresBaseFragment, TestSize.Level1)
{
    /* A '/' inside the base url fragment must not be treated as the directory
     * separator either. */
    const std::string body = BuildMetaRefreshBody("login.html");
    std::string ret = instance_->ResolvePortalRefreshUrl(
        body, "http://10.0.0.1:8080/path/generate_204#frag/x");
    EXPECT_EQ(ret, "http://10.0.0.1:8080/path/login.html");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlPathRelativeNoBasePathWithQuery, TestSize.Level1)
{
    /* When the base url has no path, the refresh url is resolved against the
     * authority root, not appended after the query string. */
    const std::string body = BuildMetaRefreshBody("login.html");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1?r=a/b");
    EXPECT_EQ(ret, "http://10.0.0.1/login.html");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlProtocolRelativeReusesScheme, TestSize.Level1)
{
    /* A protocol-relative //host refresh url reuses the base url scheme. */
    const std::string body = BuildMetaRefreshBody("//portal.example.com/login");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "https://10.0.0.1/generate_204");
    EXPECT_EQ(ret, "https://portal.example.com/login");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlNoRefreshReturnsEmpty, TestSize.Level1)
{
    /* No meta refresh means an empty result, which drives the caller fallback to
     * the original redirect/effective url. */
    const std::string body = "<html><head><title>ok</title></head><body>no refresh</body></html>";
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1/generate_204");
    EXPECT_EQ(ret, "");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlBaseUrlWithoutSchemeReturnsEmpty, TestSize.Level1)
{
    /* A relative refresh cannot be resolved when the base url has no scheme. */
    const std::string body = BuildMetaRefreshBody("/portal/index.html");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "10.0.0.1/generate_204");
    EXPECT_EQ(ret, "");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlBaseUrlWithoutAuthorityReturnsEmpty, TestSize.Level1)
{
    /* A base url with a scheme but no authority ("http:///...") cannot host a
     * resolved refresh url; the joined result is rejected as invalid. */
    const std::string body = BuildMetaRefreshBody("/portal/index.html");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http:///generate_204");
    EXPECT_EQ(ret, "");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlBaseUrlSchemeOnlyReturnsEmpty, TestSize.Level1)
{
    /* A scheme-only base url ("http://") has no authority, so a relative refresh
     * url resolves to a host-less address and is treated as invalid. */
    const std::string body = BuildMetaRefreshBody("/portal/index.html");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://");
    EXPECT_EQ(ret, "");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlEmptyBaseUrlReturnsEmpty, TestSize.Level1)
{
    /* With an empty base url there is no scheme/authority to resolve against, so
     * a relative refresh url is rejected rather than emitted host-less. */
    const std::string body = BuildMetaRefreshBody("/portal/index.html");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "");
    EXPECT_EQ(ret, "");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlWhitespaceInUrlReturnsEmpty, TestSize.Level1)
{
    /* A resolved url containing whitespace is rejected as invalid. */
    const std::string body = BuildMetaRefreshBody("http://portal.example.com/a b");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1/generate_204");
    EXPECT_EQ(ret, "");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlAngleBracketInUrlReturnsEmpty, TestSize.Level1)
{
    /* A resolved url containing angle brackets is rejected as invalid. */
    const std::string body = BuildMetaRefreshBody("http://portal.example.com/<login>");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1/generate_204");
    EXPECT_EQ(ret, "");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlOverlongUrlReturnsEmpty, TestSize.Level1)
{
    /* A resolved url beyond MAX_URL_LEN is rejected as invalid. The url length is
     * pinned explicitly to MAX_URL_LEN + 1 so the assertion exercises the open
     * upper bound rather than relying on the type of MAX_URL_LEN. */
    constexpr size_t kSchemeLen = sizeof("http://") - 1;
    constexpr size_t kOverlongUrlLen = static_cast<size_t>(MAX_URL_LEN) + 1;
    const std::string overlongUrl = "http://" + std::string(kOverlongUrlLen - kSchemeLen, 'a');
    ASSERT_EQ(overlongUrl.size(), kOverlongUrlLen);
    const std::string body = BuildMetaRefreshBody(overlongUrl);
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1/generate_204");
    EXPECT_EQ(ret, "");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlAtMaxMinusOneLengthReturnsSame, TestSize.Level1)
{
    /* A resolved url just below the upper bound (MAX_URL_LEN - 1) is accepted and
     * returned verbatim, confirming the length check rejects only lengths above
     * MAX_URL_LEN. */
    constexpr size_t kSchemeLen = sizeof("http://") - 1;
    constexpr size_t kUnderUrlLen = static_cast<size_t>(MAX_URL_LEN) - 1;
    const std::string url = "http://" + std::string(kUnderUrlLen - kSchemeLen, 'a');
    ASSERT_EQ(url.size(), kUnderUrlLen);
    const std::string body = BuildMetaRefreshBody(url);
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1/generate_204");
    EXPECT_EQ(ret, url);
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlSingleQuotedContentAttributeReturnsUrl, TestSize.Level1)
{
    /* The content attribute may be single quoted; the url is delimited by the
     * closing single quote and must be extracted intact. */
    const std::string body = BuildMetaRefreshBodyRaw("0;url=http://portal.example.com/login", '\'');
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1/generate_204");
    EXPECT_EQ(ret, "http://portal.example.com/login");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlUrlWrappedInSingleQuotesReturnsEmpty, TestSize.Level1)
{
    /* When the url itself is wrapped in single quotes inside the content value,
     * the first quote is found right after "url=", yielding an empty url that
     * cannot be resolved. */
    const std::string body = BuildMetaRefreshBody("'http://portal.example.com/login'");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1/generate_204");
    EXPECT_EQ(ret, "");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlAmpersandInQueryReturnsSame, TestSize.Level1)
{
    /* A raw '&' separating query parameters is a legal RFC 3986 character and
     * must survive resolution unchanged. */
    const std::string body = BuildMetaRefreshBody("http://portal.example.com/login?session=a&next=b");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1/generate_204");
    EXPECT_EQ(ret, "http://portal.example.com/login?session=a&next=b");
}

HWTEST_F(NetHttpProbeTest, ResolvePortalRefreshUrlHtmlEntityAmpersandReturnsLiteral, TestSize.Level1)
{
    /* HTML entities are not decoded: "&amp;" is returned literally rather than
     * collapsed to '&'. */
    const std::string body = BuildMetaRefreshBody("http://portal.example.com/login?a=1&amp;b=2");
    std::string ret = instance_->ResolvePortalRefreshUrl(body, "http://10.0.0.1/generate_204");
    EXPECT_EQ(ret, "http://portal.example.com/login?a=1&amp;b=2");
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlAbsoluteHttpReturnsTrue, TestSize.Level1)
{
    EXPECT_TRUE(instance_->IsValidPortalUrl("https://portal.example.com/login"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlExactlyMaxLengthReturnsTrue, TestSize.Level1)
{
    /* The boundary is inclusive, matching NetDetection: a url of exactly
     * MAX_URL_LEN characters is still accepted. */
    const std::string url = "http://" + std::string(MAX_URL_LEN - 7, 'a'); // 7: length of "http://"
    EXPECT_EQ(url.size(), static_cast<size_t>(MAX_URL_LEN));
    EXPECT_TRUE(instance_->IsValidPortalUrl(url));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlNonHttpSchemeReturnsFalse, TestSize.Level1)
{
    /* Only http/https schemes are acceptable portal refresh targets. */
    EXPECT_FALSE(instance_->IsValidPortalUrl("ftp://portal.example.com/login"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlEmptyReturnsFalse, TestSize.Level1)
{
    EXPECT_FALSE(instance_->IsValidPortalUrl(""));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlReachingMaxLengthReturnsFalse, TestSize.Level1)
{
    /* The boundary is inclusive: one character beyond MAX_URL_LEN is invalid. */
    const std::string url = "http://" + std::string(MAX_URL_LEN - 7 + 1, 'a'); // 7: length of "http://"
    EXPECT_EQ(url.size(), static_cast<size_t>(MAX_URL_LEN) + 1);
    EXPECT_FALSE(instance_->IsValidPortalUrl(url));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlNoAuthorityReturnsFalse, TestSize.Level1)
{
    /* A scheme immediately followed by a slash has no host authority. */
    EXPECT_FALSE(instance_->IsValidPortalUrl("http:///portal"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlWhitespaceReturnsFalse, TestSize.Level1)
{
    EXPECT_FALSE(instance_->IsValidPortalUrl("http://portal.example.com/a b"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlAngleBracketReturnsFalse, TestSize.Level1)
{
    EXPECT_FALSE(instance_->IsValidPortalUrl("http://portal.example.com/<login>"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlEmbeddedNullReturnsFalse, TestSize.Level1)
{
    /* An embedded '\0' would truncate the url when it is later used as a C
     * string, so it must be rejected. */
    std::string url = "http://portal.example.com/a";
    url.push_back('\0');
    url += "b";
    EXPECT_FALSE(instance_->IsValidPortalUrl(url));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlControlCharReturnsFalse, TestSize.Level1)
{
    /* Control characters other than the explicitly handled ones are rejected. */
    EXPECT_FALSE(instance_->IsValidPortalUrl("http://portal.example.com/a\x01" "b"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlBackslashReturnsFalse, TestSize.Level1)
{
    /* Non-RFC3986 characters such as '\' are rejected. */
    EXPECT_FALSE(instance_->IsValidPortalUrl("http://portal.example.com/a\\b"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlUpperCaseHttpsReturnsTrue, TestSize.Level1)
{
    /* Scheme matching is case-insensitive, so an upper-case HTTPS scheme is a
     * valid portal target. */
    EXPECT_TRUE(instance_->IsValidPortalUrl("HTTPS://portal.example.com/login"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlMixedCaseHttpReturnsTrue, TestSize.Level1)
{
    /* A mixed-case HTTP scheme is likewise accepted. */
    EXPECT_TRUE(instance_->IsValidPortalUrl("Http://portal.example.com/login"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlUpperCaseFtpReturnsFalse, TestSize.Level1)
{
    /* Case-insensitive matching must still reject non http/https schemes. */
    EXPECT_FALSE(instance_->IsValidPortalUrl("Ftp://portal.example.com/login"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlSingleSlashSchemeReturnsFalse, TestSize.Level1)
{
    /* A scheme followed by a single slash ("HTTP:/...") has no "//" authority
     * marker and is not a valid absolute http url. */
    EXPECT_FALSE(instance_->IsValidPortalUrl("HTTP:/portal.example.com/login"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlNonNumericPortReturnsFalse, TestSize.Level1)
{
    /* A non-numeric port is invalid. */
    EXPECT_FALSE(instance_->IsValidPortalUrl("http://portal.example.com:abc/login"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlPortAboveMaxReturnsFalse, TestSize.Level1)
{
    /* A port above 65535 overflows the valid TCP port range and is invalid. */
    EXPECT_FALSE(instance_->IsValidPortalUrl("http://portal.example.com:65536/login"));
    EXPECT_FALSE(instance_->IsValidPortalUrl("http://portal.example.com:99999/login"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlEmptyPortReturnsFalse, TestSize.Level1)
{
    /* An empty port after the colon is invalid. */
    EXPECT_FALSE(instance_->IsValidPortalUrl("http://portal.example.com:/login"));
}

HWTEST_F(NetHttpProbeTest, IsValidPortalUrlMaxPortReturnsTrue, TestSize.Level1)
{
    /* 65535 is the inclusive upper bound of the valid port range. */
    EXPECT_TRUE(instance_->IsValidPortalUrl("http://portal.example.com:65535/login"));
}
} // namespace
} // namespace NetManagerStandard
} // namespace OHOS
