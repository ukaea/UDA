---
layout: default
title: Overview and deployment
parent: Architecture
nav_order: 1
permalink: /architecture/overview/
---

{% capture narrative %}{% include_relative architecture/documentation/01-overview.md %}{% endcapture %}
{% include c4-guide.html narrative=narrative %}

For site configuration, see [Server installation]({{ '/server_installation/' | relative_url }}),
[Authentication]({{ '/authentication/' | relative_url }}), and
[Server sandboxing]({{ '/server_sandboxing/' | relative_url }}).

[Next · Requests and results]({{ '/architecture/requests/' | relative_url }})
