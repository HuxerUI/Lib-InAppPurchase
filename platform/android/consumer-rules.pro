-keep class org.huxerui.lib.inapppurchase.InAppPurchaseModule$Factory {
    public <init>();
}
-keep class org.huxerui.lib.inapppurchase.InAppPurchaseActivityProxy { *; }
-keep interface org.huxerui.lib.inapppurchase.InAppPurchaseProvider { *; }
-keep class * implements org.huxerui.lib.inapppurchase.InAppPurchaseProvider {
    public <init>();
}
